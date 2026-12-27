/* bitrate-speedtest-ping.c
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
#include <math.h>
#include <string.h>

#include "bitrate-speedtest-private.h"

#define PING_SAMPLES 10
#define MAX_IP_REPLY_LENGTH 4096

static int
compare_double (gconstpointer a,
                gconstpointer b)
{
  double x = *(const double *) a;
  double y = *(const double *) b;

  return (x > y) - (x < y);
}

typedef struct
{
  BitrateSpeedtest *self;
  guint generation;
  gint64 t0;
} PingCtx;

static void ping_next (BitrateSpeedtest *self);

static void
ping_finish (BitrateSpeedtest *self)
{
  double jitter = 0.0;

  // jitter is computed in arrival order, before the sort for the median
  for (guint i = 1; i < self->rtts->len; i++)
    jitter += fabs (g_array_index (self->rtts, double, i) -
                    g_array_index (self->rtts, double, i - 1));
  self->jitter = self->rtts->len > 1 ? jitter / (self->rtts->len - 1) : 0.0;

  if (self->rtts->len > 0)
    {
      g_array_sort (self->rtts, compare_double);
      self->ping = g_array_index (self->rtts, double, self->rtts->len / 2);
    }

  self->is_pinging = FALSE;
  bitrate_speedtest_emit_ping_finished (self);

  // a ping measured between tests has no transfer to start
  if (self->waiting_for_ping)
    {
      self->waiting_for_ping = FALSE;
      bitrate_speedtest_start_transfer (self, self->skip_download ? BITRATE_PHASE_UPLOAD
                                                                  : BITRATE_PHASE_DOWNLOAD);
    }
}

static void
ping_done_cb (GObject *source,
              GAsyncResult *res,
              gpointer user_data)
{
  PingCtx *p = user_data;
  BitrateSpeedtest *self = p->self;
  g_autoptr (GError) error = NULL;
  g_autoptr (GBytes) body = NULL;
  gboolean stale = (p->generation != self->ping_generation);
  double rtt = (g_get_monotonic_time () - p->t0) / 1000.0;

  body = soup_session_send_and_read_finish (SOUP_SESSION (source), res, &error);
  g_free (p);

  if (stale)
    {
      g_object_unref (self);
      return;
    }

  // a failed ping must not abort the download, just drop the server from the cache
  if (body == NULL)
    {
      bitrate_speedtest_invalidate_best_server (self);
      ping_finish (self);
      g_object_unref (self);
      return;
    }

  // the first sample is a warmup (connection setup), so it is skipped
  if (self->ping_sent > 1)
    g_array_append_val (self->rtts, rtt);

  ping_next (self);
  g_object_unref (self);
}

typedef struct
{
  BitrateSpeedtest *self;
  guint generation;
} IpCtx;

static char *
parse_ip_reply (const char *data,
                gsize size)
{
  g_autoptr (JsonParser) parser = json_parser_new ();
  g_autofree char *text = NULL;
  JsonNode *root;
  char *end;

  if (json_parser_load_from_data (parser, data, (gssize) size, NULL) &&
      (root = json_parser_get_root (parser)) != NULL &&
      JSON_NODE_HOLDS_OBJECT (root))
    text = g_strdup (json_object_get_string_member_with_default (json_node_get_object (root),
                                                                 "processedString", ""));
  else
    text = g_strndup (data, size);

  g_strstrip (text);
  end = strpbrk (text, " \t\r\n");
  if (end != NULL)
    *end = '\0';

  return g_hostname_is_ip_address (text) ? g_steal_pointer (&text) : NULL;
}

static void
ip_done_cb (GObject *source,
            GAsyncResult *res,
            gpointer user_data)
{
  IpCtx *ctx = user_data;
  BitrateSpeedtest *self = ctx->self;
  g_autoptr (GBytes) body = soup_session_send_and_read_finish (SOUP_SESSION (source), res, NULL);
  gboolean stale = (ctx->generation != self->generation);
  gsize size = body != NULL ? g_bytes_get_size (body) : 0;

  if (!stale && size > 0 && size < MAX_IP_REPLY_LENGTH)
    {
      char *ip = parse_ip_reply (g_bytes_get_data (body, NULL), size);

      if (ip != NULL)
        {
          g_free (self->ip);
          self->ip = ip;
        }
    }

  g_free (ctx);
  g_object_unref (self);
}

static void
fetch_ip (BitrateSpeedtest *self)
{
  IpCtx *ctx = g_new0 (IpCtx, 1);
  g_autofree char *url = bitrate_speedtest_build_url (self, "getIP.php", NULL);
  g_autoptr (SoupMessage) msg = soup_message_new (SOUP_METHOD_GET, url);

  ctx->self = g_object_ref (self);
  ctx->generation = self->generation;

  soup_session_send_and_read_async (self->session, msg, G_PRIORITY_DEFAULT,
                                    self->run_cancellable, ip_done_cb, ctx);
}

static void
ping_next (BitrateSpeedtest *self)
{
  PingCtx *p;
  g_autofree char *url = NULL;
  SoupMessage *msg;

  if (self->ping_sent >= PING_SAMPLES + 1)
    {
      ping_finish (self);
      return;
    }

  if (self->ping_sent == 0)
    fetch_ip (self);

  p = g_new0 (PingCtx, 1);
  url = bitrate_speedtest_build_url (self, self->ping_path, NULL);
  msg = soup_message_new (SOUP_METHOD_GET, url);

  p->self = g_object_ref (self);
  p->generation = self->ping_generation;
  p->t0 = g_get_monotonic_time ();
  self->ping_sent++;

  soup_session_send_and_read_async (self->session, msg, G_PRIORITY_DEFAULT,
                                    self->run_cancellable, ping_done_cb, p);
  g_object_unref (msg);
}

void
bitrate_speedtest_measure_ping (BitrateSpeedtest *self)
{
  g_array_set_size (self->rtts, 0);
  self->ping_sent = 0;
  self->ping_generation++;
  self->is_pinging = TRUE;

  ping_next (self);
}

gboolean
bitrate_speedtest_is_pinging (BitrateSpeedtest *self)
{
  g_return_val_if_fail (BITRATE_IS_SPEEDTEST (self), FALSE);

  return self->is_pinging;
}

void
bitrate_speedtest_start_ping (BitrateSpeedtest *self)
{
  // the transfer starts once the ping is done, so it can't inflate the latency
  self->waiting_for_ping = TRUE;
  bitrate_speedtest_set_phase (self, BITRATE_PHASE_PING);
  bitrate_speedtest_measure_ping (self);
}

