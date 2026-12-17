/* bitrate-speedtest.c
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

#include "config.h"

#include <libsoup/soup.h>

#include "bitrate-speedtest-private.h"
#include "bitrate-speedtest.h"

G_DEFINE_FINAL_TYPE (BitrateSpeedtest, bitrate_speedtest, G_TYPE_OBJECT)

enum
{
  SIGNAL_PHASE_CHANGED,
  SIGNAL_PROGRESS,
  SIGNAL_FINISHED,
  SIGNAL_FAILED,
  SIGNAL_SERVERS_CHANGED,
  SIGNAL_BEST_SERVER_CHANGED,
  SIGNAL_PRELOAD_CHANGED,
  SIGNAL_PING_FINISHED,
  N_SIGNALS
};

static guint signals[N_SIGNALS];

void
bitrate_speedtest_set_phase (BitrateSpeedtest *self,
                             BitratePhase phase)
{
  self->phase = phase;
  g_signal_emit (self, signals[SIGNAL_PHASE_CHANGED], 0, (int) phase);

  // between tests is the time to make sure the next Start has a server ready
  if (phase == BITRATE_PHASE_IDLE || phase == BITRATE_PHASE_DONE)
    bitrate_speedtest_preload_best_server (self);
}

void
bitrate_speedtest_emit_progress (BitrateSpeedtest *self,
                                 BitratePhase phase,
                                 double value)
{
  g_signal_emit (self, signals[SIGNAL_PROGRESS], 0, (int) phase, value);
}

void
bitrate_speedtest_emit_finished (BitrateSpeedtest *self)
{
  g_signal_emit (self, signals[SIGNAL_FINISHED], 0);
}

void
bitrate_speedtest_emit_servers_changed (BitrateSpeedtest *self)
{
  g_signal_emit (self, signals[SIGNAL_SERVERS_CHANGED], 0);
}

void
bitrate_speedtest_emit_best_server_changed (BitrateSpeedtest *self)
{
  g_signal_emit (self, signals[SIGNAL_BEST_SERVER_CHANGED], 0);
}

void
bitrate_speedtest_emit_preload_changed (BitrateSpeedtest *self)
{
  g_signal_emit (self, signals[SIGNAL_PRELOAD_CHANGED], 0);
}

void
bitrate_speedtest_emit_ping_finished (BitrateSpeedtest *self)
{
  g_signal_emit (self, signals[SIGNAL_PING_FINISHED], 0);
}

void
bitrate_speedtest_stop_tick (BitrateSpeedtest *self)
{
  if (self->tick_id != 0)
    {
      g_source_remove (self->tick_id);
      self->tick_id = 0;
    }
}

void
bitrate_speedtest_cancel_everything (BitrateSpeedtest *self)
{
  self->generation++;
  self->ping_generation++;
  self->waiting_for_preload = FALSE;
  bitrate_speedtest_stop_tick (self);

  if (self->phase_cancellable != NULL)
    {
      g_cancellable_cancel (self->phase_cancellable);
      g_clear_object (&self->phase_cancellable);
    }
  if (self->run_cancellable != NULL)
    {
      g_cancellable_cancel (self->run_cancellable);
      g_clear_object (&self->run_cancellable);
    }
}

void
bitrate_speedtest_fail (BitrateSpeedtest *self,
                        const char *message)
{
  bitrate_speedtest_cancel_everything (self);
  bitrate_speedtest_set_phase (self, BITRATE_PHASE_FAILED);
  g_signal_emit (self, signals[SIGNAL_FAILED], 0, message);
}

char *
bitrate_speedtest_build_url (BitrateSpeedtest *self,
                             const char *path,
                             const char *extra_query)
{
  const char *sep = strchr (path, '?') != NULL ? "&" : "?";

  return g_strdup_printf ("%s%s%sr=%u%s%s", self->base, path, sep,
                          g_random_int (),
                          extra_query != NULL ? "&" : "",
                          extra_query != NULL ? extra_query : "");
}

void
bitrate_speedtest_start (BitrateSpeedtest *self)
{
  g_return_if_fail (BITRATE_IS_SPEEDTEST (self));

  bitrate_speedtest_cancel_everything (self);

  self->ping = self->jitter = self->download = self->upload = 0.0;
  self->dl_bytes = self->ul_bytes = 0;
  g_clear_pointer (&self->server_name, g_free);
  g_clear_pointer (&self->ip, g_free);
  self->run_cancellable = g_cancellable_new ();

  bitrate_speedtest_select_server (self);
}

void
bitrate_speedtest_set_preferred_server (BitrateSpeedtest *self,
                                        const char *base)
{
  gboolean was_set;

  g_return_if_fail (BITRATE_IS_SPEEDTEST (self));

  was_set = self->preferred_base != NULL;

  g_free (self->preferred_base);
  self->preferred_base = (base != NULL && *base != '\0') ? g_strdup (base) : NULL;

  if (was_set && self->preferred_base == NULL)
    bitrate_speedtest_preload_best_server (self);

  // picking a server pings it right away, automatic mode pings the cached best
  // one now, or the fresh best one once the background probe finishes
  bitrate_speedtest_ping_selected_server (self);
}

void
bitrate_speedtest_cancel (BitrateSpeedtest *self)
{
  g_return_if_fail (BITRATE_IS_SPEEDTEST (self));

  if (self->phase == BITRATE_PHASE_IDLE ||
      self->phase == BITRATE_PHASE_DONE ||
      self->phase == BITRATE_PHASE_FAILED)
    return;

  bitrate_speedtest_cancel_everything (self);
  bitrate_speedtest_set_phase (self, BITRATE_PHASE_IDLE);
}

BitratePhase
bitrate_speedtest_get_phase (BitrateSpeedtest *self)
{
  return self->phase;
}
const char *
bitrate_speedtest_get_server (BitrateSpeedtest *self)
{
  return self->server_name;
}
const char *
bitrate_speedtest_get_ip (BitrateSpeedtest *self)
{
  return self->ip;
}
double
bitrate_speedtest_get_ping (BitrateSpeedtest *self)
{
  return self->ping;
}
double
bitrate_speedtest_get_jitter (BitrateSpeedtest *self)
{
  return self->jitter;
}
double
bitrate_speedtest_get_download (BitrateSpeedtest *self)
{
  return self->download;
}
double
bitrate_speedtest_get_upload (BitrateSpeedtest *self)
{
  return self->upload;
}

static void
bitrate_speedtest_finalize (GObject *object)
{
  BitrateSpeedtest *self = BITRATE_SPEEDTEST (object);

  bitrate_speedtest_cancel_everything (self);

  // no signals here: the object is already going away
  self->preload_generation++;
  if (self->preload_cancellable != NULL)
    {
      g_cancellable_cancel (self->preload_cancellable);
      g_clear_object (&self->preload_cancellable);
    }
  g_clear_pointer (&self->best_cached, bitrate_speedtest_candidate_free);

  if (self->preload_timeout_id != 0)
    {
      g_source_remove (self->preload_timeout_id);
      self->preload_timeout_id = 0;
    }

  g_clear_object (&self->session);
  g_clear_pointer (&self->candidates, g_ptr_array_unref);
  g_clear_pointer (&self->servers, g_ptr_array_unref);
  g_free (self->preferred_base);
  g_clear_pointer (&self->custom, bitrate_speedtest_candidate_free);
  g_clear_pointer (&self->rtts, g_array_unref);
  g_clear_pointer (&self->upload_blob, g_bytes_unref);
  g_free (self->server_name);
  g_free (self->ip);
  g_free (self->base);
  g_free (self->dl_path);
  g_free (self->ul_path);
  g_free (self->ping_path);

  G_OBJECT_CLASS (bitrate_speedtest_parent_class)->finalize (object);
}

static void
bitrate_speedtest_class_init (BitrateSpeedtestClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);

  object_class->finalize = bitrate_speedtest_finalize;

  signals[SIGNAL_PHASE_CHANGED] =
      g_signal_new ("phase-changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                    0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_INT);
  signals[SIGNAL_PROGRESS] =
      g_signal_new ("progress", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                    0, NULL, NULL, NULL, G_TYPE_NONE, 2, G_TYPE_INT, G_TYPE_DOUBLE);
  signals[SIGNAL_FINISHED] =
      g_signal_new ("finished", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                    0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  signals[SIGNAL_FAILED] =
      g_signal_new ("failed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                    0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
  signals[SIGNAL_SERVERS_CHANGED] =
      g_signal_new ("servers-changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                    0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  signals[SIGNAL_BEST_SERVER_CHANGED] =
      g_signal_new ("best-server-changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                    0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  signals[SIGNAL_PRELOAD_CHANGED] =
      g_signal_new ("preload-changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                    0, NULL, NULL, NULL, G_TYPE_NONE, 0);
  signals[SIGNAL_PING_FINISHED] =
      g_signal_new ("ping-finished", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                    0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
bitrate_speedtest_init (BitrateSpeedtest *self)
{
  self->session = soup_session_new_with_options ("user-agent",
                                                 "Bitrate/" PACKAGE_VERSION,
                                                 "timeout", 15,
                                                 NULL);
  self->servers = g_ptr_array_new_with_free_func ((GDestroyNotify) bitrate_speedtest_candidate_free);
  self->candidates = g_ptr_array_new ();
  self->rtts = g_array_new (FALSE, FALSE, sizeof (double));
  self->phase = BITRATE_PHASE_IDLE;
  self->preload_enabled = TRUE;
  self->test_seconds = DEFAULT_TEST_SECONDS;

  bitrate_speedtest_watch_network (self);
}

void
bitrate_speedtest_set_test_duration (BitrateSpeedtest *self, guint seconds)
{
  g_return_if_fail (BITRATE_IS_SPEEDTEST (self));

  self->test_seconds = CLAMP (seconds, MIN_TEST_SECONDS, MAX_TEST_SECONDS);
}

void
bitrate_speedtest_set_skip_phases (BitrateSpeedtest *self,
                                   gboolean skip_download,
                                   gboolean skip_upload)
{
  g_return_if_fail (BITRATE_IS_SPEEDTEST (self));

  // a test with nothing to transfer makes no sense
  if (skip_download && skip_upload)
    skip_download = FALSE;

  self->skip_download = skip_download;
  self->skip_upload = skip_upload;
}

BitrateSpeedtest *
bitrate_speedtest_new (void)
{
  return g_object_new (BITRATE_TYPE_SPEEDTEST, NULL);
}

gint64
bitrate_speedtest_get_data_used (BitrateSpeedtest *self)
{
  g_return_val_if_fail (BITRATE_IS_SPEEDTEST (self), 0);

  if (self->phase == BITRATE_PHASE_DOWNLOAD)
    return self->bytes;

  if (self->phase == BITRATE_PHASE_UPLOAD)
    return self->dl_bytes + self->bytes;

  return self->dl_bytes + self->ul_bytes;
}

