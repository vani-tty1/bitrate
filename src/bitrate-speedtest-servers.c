/* bitrate-speedtest-servers.c
 *
 * Copyright 2026 Giovanni
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <json-glib/json-glib.h>
#include <libsoup/soup.h>

#include "bitrate-speedtest-private.h"

#ifndef LIBRESPEED_LIST_URL
#define LIBRESPEED_LIST_URL "https://librespeed.org/backend-servers/servers.php"
#endif

#define MAX_LIBRESPEED_CANDIDATES 10

// how long a background-probed best server is trusted, and how many probes
// run at once (more than the session's connection limit would only queue,
// and queueing time would count as latency)
#define BEST_SERVER_TTL_SECONDS (120)
#define NETWORK_SETTLE_SECONDS 2
#define PRELOAD_CONCURRENCY 8

void
bitrate_speedtest_candidate_free (Candidate *c)
{
  g_free (c->name);
  g_free (c->base);
  g_free (c->dl_path);
  g_free (c->ul_path);
  g_free (c->ping_path);
  g_free (c);
}

static char *
normalize_base (const char *server)
{
  g_autofree char *tmp = NULL;

  if (server == NULL || *server == '\0')
    return NULL;

  if (g_str_has_prefix (server, "//"))
    tmp = g_strconcat ("https:", server, NULL);
  else if (g_str_has_prefix (server, "https://"))
    tmp = g_strdup (server);
  else
    return NULL;

  if (g_str_has_suffix (tmp, "/"))
    return g_steal_pointer (&tmp);

  return g_strconcat (tmp, "/", NULL);
}

static Candidate *
candidate_new (BitrateBackend backend,
               const char *name,
               char *base,
               guint rank)
{
  Candidate *c = g_new0 (Candidate, 1);

  c->backend = backend;
  c->name = g_strdup_printf ("%s", name);
  c->base = base;
  c->rank = rank;

  c->dl_path = g_strdup ("garbage.php");
  c->ul_path = g_strdup ("empty.php");
  c->ping_path = g_strdup ("empty.php");

  return c;
}

static Candidate *
find_by_base (BitrateSpeedtest *self,
              const char *base)
{
  for (guint i = 0; base != NULL && i < self->servers->len; i++)
    {
      Candidate *c = g_ptr_array_index (self->servers, i);

      if (g_strcmp0 (c->base, base) == 0)
        return c;
    }

  if (base != NULL && self->custom != NULL && g_strcmp0 (self->custom->base, base) == 0)
    return self->custom;

  return NULL;
}

typedef struct
{
  BitrateSpeedtest *self;
  guint generation;
  Candidate *candidate;
  gint64 t0;
} ProbeCtx;

static void
use_candidate (BitrateSpeedtest *self,
               Candidate *c)
{
  g_free (self->server_name);
  g_free (self->base);
  g_free (self->dl_path);
  g_free (self->ul_path);
  g_free (self->ping_path);

  self->backend = c->backend;
  self->server_name = g_strdup (c->name);
  self->base = g_strdup (c->base);
  self->dl_path = g_strdup (c->dl_path);
  self->ul_path = g_strdup (c->ul_path);
  self->ping_path = g_strdup (c->ping_path);
}

static Candidate *
candidate_dup (const Candidate *c)
{
  Candidate *copy = g_new0 (Candidate, 1);

  copy->name = g_strdup (c->name);
  copy->base = g_strdup (c->base);
  copy->dl_path = g_strdup (c->dl_path);
  copy->ul_path = g_strdup (c->ul_path);
  copy->ping_path = g_strdup (c->ping_path);
  copy->backend = c->backend;
  copy->rank = c->rank;

  return copy;
}

static gboolean
best_server_is_fresh (BitrateSpeedtest *self)
{
  return self->best_cached != NULL &&
         g_get_monotonic_time () - self->best_cached_at <
             (gint64) BEST_SERVER_TTL_SECONDS * G_USEC_PER_SEC;
}

static gboolean
test_is_idle (BitrateSpeedtest *self)
{
  return self->phase == BITRATE_PHASE_IDLE ||
         self->phase == BITRATE_PHASE_DONE ||
         self->phase == BITRATE_PHASE_FAILED;
}

// Probing only makes sense in automatic mode, between tests, with servers known,
// and never on a metered connection, Start probes lazily there instead
static gboolean
preload_wanted (BitrateSpeedtest *self)
{
  const char *override = g_getenv ("BITRATE_SERVER_URL");

  return self->preload_enabled &&
         !g_network_monitor_get_network_metered (g_network_monitor_get_default ()) &&
         test_is_idle (self) &&
         (override == NULL || *override == '\0') &&
         find_by_base (self, self->preferred_base) == NULL &&
         self->candidates->len > 0;
}

void
bitrate_speedtest_ping_selected_server (BitrateSpeedtest *self)
{
  Candidate *server = find_by_base (self, self->preferred_base);

  if (server == NULL && best_server_is_fresh (self))
    server = self->best_cached;

  if (server == NULL || !test_is_idle (self) || !self->preload_enabled ||
      g_network_monitor_get_network_metered (g_network_monitor_get_default ()))
    return;

  // a background probe would compete with the ping and inflate its latency
  bitrate_speedtest_cancel_preload (self);

  use_candidate (self, server);
  bitrate_speedtest_measure_ping (self);
}

typedef struct
{
  BitrateSpeedtest *self;
  guint generation;
  Candidate *candidate;
  gint64 t0;
} PreloadCtx;

static void preload_launch_next (BitrateSpeedtest *self);

void
bitrate_speedtest_cancel_preload (BitrateSpeedtest *self)
{
  gboolean was_running = self->preload_cancellable != NULL;

  self->preload_generation++;
  self->preload_best = NULL;
  self->preload_next = 0;
  self->preload_pending = 0;

  if (was_running)
    {
      g_cancellable_cancel (self->preload_cancellable);
      g_clear_object (&self->preload_cancellable);
      bitrate_speedtest_emit_preload_changed (self);
    }
}

void
bitrate_speedtest_invalidate_best_server (BitrateSpeedtest *self)
{
  g_clear_pointer (&self->best_cached, bitrate_speedtest_candidate_free);
}

// a pending refresh timer is left alone, it does nothing while probing is unwanted
static void
preload_pause (BitrateSpeedtest *self)
{
  // a running test may be waiting on the probe
  if (test_is_idle (self))
    bitrate_speedtest_cancel_preload (self);
}

static gboolean
preload_timeout_cb (gpointer user_data)
{
  BitrateSpeedtest *self = user_data;

  self->preload_timeout_id = 0;
  bitrate_speedtest_preload_best_server (self);

  return G_SOURCE_REMOVE;
}

static void
schedule_preload (BitrateSpeedtest *self,
                  guint seconds)
{
  if (self->preload_timeout_id != 0)
    g_source_remove (self->preload_timeout_id);

  // +1: a seconds timer may fire up to a second early, before the cache expired
  self->preload_timeout_id = g_timeout_add_seconds (seconds + 1, preload_timeout_cb, self);
}

static void
preload_finished (BitrateSpeedtest *self)
{
  Candidate *best = self->preload_best;
  gboolean waiting = self->waiting_for_preload;

  g_clear_object (&self->preload_cancellable);
  self->preload_best = NULL;
  self->waiting_for_preload = FALSE;

  if (best != NULL)
    {
      g_clear_pointer (&self->best_cached, bitrate_speedtest_candidate_free);
      self->best_cached = candidate_dup (best);
      self->best_cached_at = g_get_monotonic_time ();

      // keep it fresh for as long as the app stays open
      schedule_preload (self, BEST_SERVER_TTL_SECONDS);
      bitrate_speedtest_emit_best_server_changed (self);
    }

  // ping first, so that listeners never see an idle gap between probe and ping
  if (!waiting && best != NULL)
    bitrate_speedtest_ping_selected_server (self);

  bitrate_speedtest_emit_preload_changed (self);

  if (!waiting)
    return;

  if (best == NULL)
    {
      bitrate_speedtest_fail (self, "Could not reach any speed test server.");
      return;
    }
  use_candidate (self, best);
  bitrate_speedtest_start_ping (self);
}

static void
preload_done_cb (GObject *source,
                 GAsyncResult *res,
                 gpointer user_data)
{
  PreloadCtx *p = user_data;
  BitrateSpeedtest *self = p->self;
  g_autoptr (GError) error = NULL;
  g_autoptr (GBytes) body = NULL;

  body = soup_session_send_and_read_finish (SOUP_SESSION (source), res, &error);

  if (p->generation == self->preload_generation)
    {
      if (body != NULL)
        {
          double rtt = (g_get_monotonic_time () - p->t0) / 1000.0;

          if (self->preload_best == NULL || rtt < self->preload_best_rtt)
            {
              self->preload_best = p->candidate;
              self->preload_best_rtt = rtt;
            }
        }

      if (self->preload_next < self->candidates->len)
        preload_launch_next (self);

      if (--self->preload_pending == 0)
        preload_finished (self);
    }

  g_free (p);
  g_object_unref (self);
}

static void
preload_launch_next (BitrateSpeedtest *self)
{
  Candidate *c = g_ptr_array_index (self->candidates, self->preload_next++);
  PreloadCtx *p = g_new0 (PreloadCtx, 1);
  g_autofree char *url = g_strdup_printf ("%s%s?r=%u", c->base, c->ping_path,
                                          g_random_int ());
  SoupMessage *msg = soup_message_new (SOUP_METHOD_GET, url);

  p->self = g_object_ref (self);
  p->generation = self->preload_generation;
  p->candidate = c;
  p->t0 = g_get_monotonic_time ();

  soup_session_send_and_read_async (self->session, msg, G_PRIORITY_DEFAULT,
                                    self->preload_cancellable, preload_done_cb, p);
  g_object_unref (msg);
}

static void
start_preload (BitrateSpeedtest *self)
{
  guint n;

  bitrate_speedtest_cancel_preload (self);

  self->preload_cancellable = g_cancellable_new ();
  self->preload_pending = (int) self->candidates->len;
  n = MIN ((guint) PRELOAD_CONCURRENCY, self->candidates->len);

  for (guint i = 0; i < n; i++)
    preload_launch_next (self);

  bitrate_speedtest_emit_preload_changed (self);
}

void
bitrate_speedtest_preload_best_server (BitrateSpeedtest *self)
{
  if (self->preload_cancellable != NULL || best_server_is_fresh (self))
    return;

  if (preload_wanted (self))
    start_preload (self);
}

void
bitrate_speedtest_set_preload_enabled (BitrateSpeedtest *self,
                                       gboolean enabled)
{
  g_return_if_fail (BITRATE_IS_SPEEDTEST (self));

  if (self->preload_enabled == enabled)
    return;

  self->preload_enabled = enabled;

  if (enabled)
    bitrate_speedtest_preload_best_server (self);
  else
    preload_pause (self);
}

static void
on_metered_changed (GNetworkMonitor *monitor,
                    GParamSpec *pspec,
                    BitrateSpeedtest *self)
{
  if (g_network_monitor_get_network_metered (monitor))
    preload_pause (self);
  else
    bitrate_speedtest_preload_best_server (self);
}

static void
on_network_changed (GNetworkMonitor *monitor,
                    gboolean available,
                    BitrateSpeedtest *self)
{
  // latency measured on the old network says nothing about the new one,
  // a running test does its own thing, so only act between tests
  if (!test_is_idle (self))
    return;

  bitrate_speedtest_cancel_preload (self);
  bitrate_speedtest_invalidate_best_server (self);

  if (available)
    schedule_preload (self, NETWORK_SETTLE_SECONDS);
}

void
bitrate_speedtest_watch_network (BitrateSpeedtest *self)
{
  g_signal_connect_object (g_network_monitor_get_default (), "network-changed",
                           G_CALLBACK (on_network_changed), self, 0);
  g_signal_connect_object (g_network_monitor_get_default (), "notify::network-metered",
                           G_CALLBACK (on_metered_changed), self, 0);
}

const char *
bitrate_speedtest_get_best_server (BitrateSpeedtest *self)
{
  g_return_val_if_fail (BITRATE_IS_SPEEDTEST (self), NULL);

  return best_server_is_fresh (self) ? self->best_cached->name : NULL;
}

gboolean
bitrate_speedtest_is_preloading (BitrateSpeedtest *self)
{
  g_return_val_if_fail (BITRATE_IS_SPEEDTEST (self), FALSE);

  return self->preload_cancellable != NULL;
}

// (name, backend, base, dl path, ul path, ping path, Unix time measured)
GVariant *
bitrate_speedtest_get_best_server_state (BitrateSpeedtest *self)
{
  Candidate *c = self->best_cached;
  gint64 age;

  g_return_val_if_fail (BITRATE_IS_SPEEDTEST (self), NULL);

  if (!best_server_is_fresh (self))
    return NULL;

  age = (g_get_monotonic_time () - self->best_cached_at) / G_USEC_PER_SEC;

  return g_variant_ref_sink (g_variant_new ("(sissssx)", c->name, (gint32) c->backend, c->base,
                                            c->dl_path, c->ul_path, c->ping_path,
                                            g_get_real_time () / G_USEC_PER_SEC - age));
}

// paths come from a settings file, so only accept plain relative ones
static gboolean
valid_cached_path (const char *path)
{
  return path != NULL && *path != '\0' && path[0] != '/' &&
         strstr (path, "://") == NULL && strchr (path, ' ') == NULL;
}

void
bitrate_speedtest_set_best_server_state (BitrateSpeedtest *self,
                                         GVariant *state)
{
  const char *name, *base, *dl, *ul, *ping;
  g_autofree char *checked_base = NULL;
  gint32 backend;
  gint64 saved, age;
  Candidate *c;

  g_return_if_fail (BITRATE_IS_SPEEDTEST (self));

  if (state == NULL || !g_variant_is_of_type (state, G_VARIANT_TYPE ("(sissssx)")) ||
      best_server_is_fresh (self))
    return;

  g_variant_get (state, "(&si&s&s&s&sx)", &name, &backend, &base, &dl, &ul, &ping, &saved);

  age = g_get_real_time () / G_USEC_PER_SEC - saved;
  checked_base = normalize_base (base);

  if (age < 0 || age >= BEST_SERVER_TTL_SECONDS ||
      backend < 0 || backend >= BITRATE_N_BACKENDS ||
      *name == '\0' || g_strcmp0 (checked_base, base) != 0 ||
      !valid_cached_path (dl) || !valid_cached_path (ul) || !valid_cached_path (ping))
    return;

  c = g_new0 (Candidate, 1);
  c->name = g_strdup (name);
  c->base = g_strdup (base);
  c->dl_path = g_strdup (dl);
  c->ul_path = g_strdup (ul);
  c->ping_path = g_strdup (ping);
  c->backend = (BitrateBackend) backend;

  g_clear_pointer (&self->best_cached, bitrate_speedtest_candidate_free);
  self->best_cached = c;
  self->best_cached_at = g_get_monotonic_time () - age * G_USEC_PER_SEC;

  // refresh it once it expires
  schedule_preload (self, (guint) (BEST_SERVER_TTL_SECONDS - age));
}

static void
probe_done_cb (GObject *source,
               GAsyncResult *res,
               gpointer user_data)
{
  ProbeCtx *p = user_data;
  BitrateSpeedtest *self = p->self;
  g_autoptr (GError) error = NULL;
  g_autoptr (GBytes) body = NULL;
  gboolean stale = (p->generation != self->generation);

  body = soup_session_send_and_read_finish (SOUP_SESSION (source), res, &error);

  if (stale)
    goto out;

  if (body != NULL)
    p->candidate->rtt = (g_get_monotonic_time () - p->t0) / 1000.0;

  if (--self->probes_pending == 0)
    {
      Candidate *best = NULL;

      for (guint i = 0; i < self->candidates->len; i++)
        {
          Candidate *c = g_ptr_array_index (self->candidates, i);

          if (c->rtt > 0 && (best == NULL || c->rtt < best->rtt))
            best = c;
        }

      if (best == NULL)
        {
          bitrate_speedtest_fail (self, "Could not reach any speed test server.");
        }
      else
        {
          use_candidate (self, best);
          bitrate_speedtest_start_ping (self);
        }
    }

out:
  g_free (p);
  g_object_unref (self);
}

static void
probe_candidates (BitrateSpeedtest *self)
{
  if (self->candidates->len == 0)
    {
      bitrate_speedtest_fail (self, "No speed test servers are available.");
      return;
    }

  self->probes_pending = (int) self->candidates->len;

  for (guint i = 0; i < self->candidates->len; i++)
    {
      Candidate *c = g_ptr_array_index (self->candidates, i);
      ProbeCtx *p = g_new0 (ProbeCtx, 1);
      g_autofree char *url = g_strdup_printf ("%s%s?r=%u", c->base, c->ping_path,
                                              g_random_int ());
      SoupMessage *msg = soup_message_new (SOUP_METHOD_GET, url);

      c->rtt = 0;
      p->self = g_object_ref (self);
      p->generation = self->generation;
      p->candidate = c;
      p->t0 = g_get_monotonic_time ();

      soup_session_send_and_read_async (self->session, msg, G_PRIORITY_DEFAULT,
                                        self->run_cancellable, probe_done_cb, p);
      g_object_unref (msg);
    }
}

static int
compare_by_name (gconstpointer a,
                 gconstpointer b)
{
  const Candidate *x = *(Candidate *const *) a;
  const Candidate *y = *(Candidate *const *) b;

  return g_utf8_collate (x->name, y->name);
}

/* The automatic latency probe only covers the best few servers of each list,
 * so rebuild that subset whenever a list arrives. */
static void
rebuild_candidates (BitrateSpeedtest *self)
{
  g_ptr_array_set_size (self->candidates, 0);

  for (guint i = 0; i < self->servers->len; i++)
    {
      Candidate *c = g_ptr_array_index (self->servers, i);

      if (c->rank < MAX_LIBRESPEED_CANDIDATES)
        g_ptr_array_add (self->candidates, c);
    }
}

static JsonArray *
load_json_array (GBytes *bytes,
                 JsonParser *parser)
{
  g_autoptr (GError) error = NULL;
  gsize len;
  const char *data = g_bytes_get_data (bytes, &len);

  if (!json_parser_load_from_data (parser, data, (gssize) len, &error) ||
      !JSON_NODE_HOLDS_ARRAY (json_parser_get_root (parser)))
    return NULL;

  return json_node_get_array (json_parser_get_root (parser));
}

static const char *
parse_librespeed_list (BitrateSpeedtest *self,
                       GBytes *bytes)
{
  g_autoptr (JsonParser) parser = json_parser_new ();
  JsonArray *arr = load_json_array (bytes, parser);
  guint added = 0;
  // servers added by a refresh rank after the known ones, so the automatic
  // probe keeps covering the same best few servers
  guint next_rank = self->servers->len;

  if (arr == NULL)
    return "The LibreSpeed server list could not be read.";

  for (guint i = 0; i < json_array_get_length (arr); i++)
    {
      JsonObject *o = json_array_get_object_element (arr, i);
      g_autofree char *base = NULL;
      Candidate *c;

      if (o == NULL)
        continue;

      base = normalize_base (json_object_get_string_member_with_default (o, "server", NULL));
      if (base == NULL || find_by_base (self, base) != NULL)
        continue;

      c = candidate_new (BITRATE_BACKEND_LIBRESPEED,
                         json_object_get_string_member_with_default (o, "name", base),
                         g_steal_pointer (&base), next_rank++);
      added++;
      g_free (c->dl_path);
      g_free (c->ul_path);
      g_free (c->ping_path);
      c->dl_path = g_strdup (json_object_get_string_member_with_default (o, "dlURL", "garbage.php"));
      c->ul_path = g_strdup (json_object_get_string_member_with_default (o, "ulURL", "empty.php"));
      c->ping_path = g_strdup (json_object_get_string_member_with_default (o, "pingURL", "empty.php"));
      g_ptr_array_add (self->servers, c);
    }

  // a refresh that finds nothing new is fine, only a first load must not be empty
  if (added == 0 && self->servers->len == 0)
    return "The LibreSpeed server list was empty.";

  return NULL;
}

static const char *
parse_server_list (BitrateSpeedtest *self,
                   BitrateBackend backend,
                   GBytes *bytes)
{
  const char *failure = parse_librespeed_list (self, bytes);

  if (failure != NULL)
    return failure;

  self->loaded[backend] = TRUE;
  g_ptr_array_sort (self->servers, compare_by_name);
  rebuild_candidates (self);
  bitrate_speedtest_emit_servers_changed (self);

  // the candidate set just changed, so any earlier probe is out of date
  // (unless the cached result is still good, e.g. restored from last time)
  if (!best_server_is_fresh (self) && preload_wanted (self))
    start_preload (self);

  return NULL;
}

static void
choose_server (BitrateSpeedtest *self)
{
  Candidate *preferred = find_by_base (self, self->preferred_base);

  if (preferred != NULL)
    {
      use_candidate (self, preferred);
      bitrate_speedtest_start_ping (self);
      return;
    }

  // already probed in the background: skip the lookup entirely
  if (best_server_is_fresh (self))
    {
      // a refresh still in flight would compete with the latency test
      bitrate_speedtest_cancel_preload (self);
      use_candidate (self, self->best_cached);
      bitrate_speedtest_start_ping (self);
      return;
    }

  if (self->phase != BITRATE_PHASE_SERVER)
    bitrate_speedtest_set_phase (self, BITRATE_PHASE_SERVER);

  // wait for it instead of starting a
  // second one (preload_finished carries on with the test)
  if (self->preload_cancellable != NULL)
    {
      self->waiting_for_preload = TRUE;
      return;
    }

  probe_candidates (self);
}

typedef struct
{
  BitrateSpeedtest *self;
  BitrateBackend backend;
  gboolean for_run;
  guint generation;
} ListCtx;

static void
list_done_cb (GObject *source,
              GAsyncResult *res,
              gpointer user_data)
{
  ListCtx *l = user_data;
  BitrateSpeedtest *self = l->self;
  g_autoptr (GBytes) bytes = soup_session_send_and_read_finish (SOUP_SESSION (source), res, NULL);
  gboolean stale = l->for_run && l->generation != self->generation;

  // either list may arrive first, and one failing must not block the other
  if (bytes != NULL && !self->loaded[l->backend])
    parse_server_list (self, l->backend, bytes);

  // a failed download counts as finished too, so that Start can retry it
  if (!l->for_run)
    {
      self->initial_lists_pending--;
      bitrate_speedtest_emit_preload_changed (self);
    }

  if (l->for_run && !stale && --self->lists_pending == 0)
    {
      if (self->candidates->len == 0 && find_by_base (self, self->preferred_base) == NULL)
        bitrate_speedtest_fail (self, "Could not download the server list. Check your connection.");
      else
        choose_server (self);
    }

  g_free (l);
  g_object_unref (self);
}

static void
fetch_list (BitrateSpeedtest *self,
            BitrateBackend backend,
            gboolean for_run)
{
  g_autoptr (SoupMessage) msg = NULL;
  ListCtx *l = g_new0 (ListCtx, 1);

  msg = soup_message_new (SOUP_METHOD_GET, LIBRESPEED_LIST_URL);
  l->self = g_object_ref (self);
  l->backend = backend;
  l->for_run = for_run;
  l->generation = self->generation;

  soup_session_send_and_read_async (self->session, msg, G_PRIORITY_DEFAULT,
                                    for_run ? self->run_cancellable : NULL,
                                    list_done_cb, l);
}

void
bitrate_speedtest_load_servers (BitrateSpeedtest *self)
{
  g_return_if_fail (BITRATE_IS_SPEEDTEST (self));

  for (int b = 0; b < BITRATE_N_BACKENDS; b++)
    {
      if (!self->loaded[b])
        {
          self->initial_lists_pending++;
          fetch_list (self, b, FALSE);
        }
    }

  bitrate_speedtest_emit_preload_changed (self);
}

gboolean
bitrate_speedtest_is_loading_servers (BitrateSpeedtest *self)
{
  g_return_val_if_fail (BITRATE_IS_SPEEDTEST (self), FALSE);

  // refreshing an expired best server does not count
  return self->initial_lists_pending > 0 ||
         (self->preload_cancellable != NULL && self->best_cached == NULL);
}

static char *
build_refresh_error_log (RefreshCtx *refresh,
                         const GError *error,
                         const char *parse_failure)
{
  g_autoptr (GDateTime) now = g_date_time_new_now_local ();
  g_autofree char *time = g_date_time_format_iso8601 (now);
  GString *log = g_string_new (NULL);

  g_string_append_printf (log, "Time: %s\n", time);
  g_string_append_printf (log, "Request: GET %s\n", LIBRESPEED_LIST_URL);
  g_string_append_printf (log, "Network available: %s\n",
                          g_network_monitor_get_network_available (g_network_monitor_get_default ())
                              ? "yes"
                              : "no");
  g_string_append_printf (log, "HTTP status: %u %s\n", soup_message_get_status (refresh->msg),
                          soup_message_get_reason_phrase (refresh->msg) != NULL
                              ? soup_message_get_reason_phrase (refresh->msg)
                              : "");

  if (error != NULL)
    g_string_append_printf (log, "Error: %s (%s, code %d)\n", error->message,
                            g_quark_to_string (error->domain), error->code);

  if (parse_failure != NULL)
    g_string_append_printf (log, "Error: %s\n", parse_failure);

  return g_string_free (log, FALSE);
}

static void
refresh_done_cb (GObject *source,
                 GAsyncResult *res,
                 gpointer user_data)
{
  RefreshCtx *refresh = user_data;
  BitrateSpeedtest *self = refresh->self;
  g_autoptr (GError) error = NULL;
  g_autoptr (GBytes) bytes = soup_session_send_and_read_finish (SOUP_SESSION (source), res, &error);
  const char *parse_failure = NULL;
  g_autofree char *error_log = NULL;

  if (bytes != NULL)
    parse_failure = parse_server_list (self, BITRATE_BACKEND_LIBRESPEED, bytes);

  if (bytes == NULL || parse_failure != NULL)
    error_log = build_refresh_error_log (refresh, error, parse_failure);

  refresh->refreshed (error_log, refresh->user_data);

  g_object_unref (refresh->msg);
  g_free (refresh);
  g_object_unref (self);
}

void
bitrate_speedtest_refresh_servers (BitrateSpeedtest *self,
                                   BitrateServerListRefreshed refreshed,
                                   gpointer user_data)
{
  SoupMessage *msg;
  RefreshCtx *refresh;

  g_return_if_fail (BITRATE_IS_SPEEDTEST (self));
  g_return_if_fail (refreshed != NULL);

  msg = soup_message_new (SOUP_METHOD_GET, LIBRESPEED_LIST_URL);
  refresh = g_new0 (RefreshCtx, 1);
  refresh->self = g_object_ref (self);
  refresh->msg = msg;
  refresh->refreshed = refreshed;
  refresh->user_data = user_data;

  soup_session_send_and_read_async (self->session, msg, G_PRIORITY_DEFAULT, NULL,
                                    refresh_done_cb, refresh);
}

void
bitrate_speedtest_set_custom_server (BitrateSpeedtest *self,
                                     const char *base)
{
  g_return_if_fail (BITRATE_IS_SPEEDTEST (self));

  g_clear_pointer (&self->custom, bitrate_speedtest_candidate_free);

  if (base != NULL && *base != '\0')
    self->custom = candidate_new (BITRATE_BACKEND_LIBRESPEED, base, g_strdup (base), G_MAXUINT);
}

guint
bitrate_speedtest_get_n_servers (BitrateSpeedtest *self)
{
  g_return_val_if_fail (BITRATE_IS_SPEEDTEST (self), 0);

  return self->servers->len;
}

const char *
bitrate_speedtest_get_server_name_at (BitrateSpeedtest *self,
                                      guint index)
{
  Candidate *c;

  g_return_val_if_fail (BITRATE_IS_SPEEDTEST (self), NULL);
  g_return_val_if_fail (index < self->servers->len, NULL);

  c = g_ptr_array_index (self->servers, index);
  return c->name;
}

const char *
bitrate_speedtest_get_server_base_at (BitrateSpeedtest *self,
                                      guint index)
{
  Candidate *c;

  g_return_val_if_fail (BITRATE_IS_SPEEDTEST (self), NULL);
  g_return_val_if_fail (index < self->servers->len, NULL);

  c = g_ptr_array_index (self->servers, index);
  return c->base;
}

void
bitrate_speedtest_select_server (BitrateSpeedtest *self)
{
  const char *override;
  gboolean all_loaded = TRUE;

  // BITRATE_SERVER_URL=http://host:port/path/
  override = g_getenv ("BITRATE_SERVER_URL");
  if (override != NULL && *override != '\0')
    {
      Candidate *c = candidate_new (BITRATE_BACKEND_LIBRESPEED, override,
                                    g_str_has_suffix (override, "/") ? g_strdup (override)
                                                                     : g_strconcat (override, "/", NULL),
                                    0);

      use_candidate (self, c);
      bitrate_speedtest_candidate_free (c);
      bitrate_speedtest_start_ping (self);
      return;
    }

  for (int b = 0; b < BITRATE_N_BACKENDS; b++)
    all_loaded = all_loaded && self->loaded[b];

  // a server picked in the UI doesn't need the other lists, or any list at all,
  // and neither does a best server that was already probed
  if (all_loaded || find_by_base (self, self->preferred_base) != NULL ||
      (self->preferred_base == NULL && best_server_is_fresh (self)))
    {
      choose_server (self);
      return;
    }

  bitrate_speedtest_set_phase (self, BITRATE_PHASE_SERVER);

  self->lists_pending = 0;
  for (int b = 0; b < BITRATE_N_BACKENDS; b++)
    {
      if (!self->loaded[b])
        self->lists_pending++;
    }
  for (int b = 0; b < BITRATE_N_BACKENDS; b++)
    {
      if (!self->loaded[b])
        fetch_list (self, b, TRUE);
    }
}

