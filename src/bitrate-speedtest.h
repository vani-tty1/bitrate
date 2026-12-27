/* bitrate-speedtest.h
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

#pragma once

#include <glib-object.h>

G_BEGIN_DECLS

#define BITRATE_TYPE_SPEEDTEST (bitrate_speedtest_get_type ())

G_DECLARE_FINAL_TYPE (BitrateSpeedtest, bitrate_speedtest, BITRATE, SPEEDTEST, GObject)

typedef enum
{
  BITRATE_PHASE_IDLE,
  BITRATE_PHASE_SERVER,
  BITRATE_PHASE_PING,
  BITRATE_PHASE_DOWNLOAD,
  BITRATE_PHASE_UPLOAD,
  BITRATE_PHASE_DONE,
  BITRATE_PHASE_FAILED,
} BitratePhase;

// Which kind of speed test server an endpoint is.
typedef enum
{
  BITRATE_BACKEND_LIBRESPEED,
  BITRATE_N_BACKENDS,
} BitrateBackend;

BitrateSpeedtest *bitrate_speedtest_new (void);

void bitrate_speedtest_start (BitrateSpeedtest *self);
void bitrate_speedtest_cancel (BitrateSpeedtest *self);

// Seconds each of the download and upload phases runs. Clamped to 5-30.
void bitrate_speedtest_set_test_duration (BitrateSpeedtest *self, guint seconds);

// Skip the download and/or upload phase. Skipping both is ignored, download still runs.
void bitrate_speedtest_set_skip_phases (BitrateSpeedtest *self, gboolean skip_download, gboolean skip_upload);

void bitrate_speedtest_load_servers (BitrateSpeedtest *self);
// TRUE while there is no server ready yet, "preload-changed" reports updates
gboolean bitrate_speedtest_is_loading_servers (BitrateSpeedtest *self);

// Called exactly once when a refresh ends. error_log is NULL on success,
// otherwise a multi-line description of what went wrong, meant for a bug report.
typedef void (*BitrateServerListRefreshed) (const char *error_log, gpointer user_data);

// Downloads the server list again and adds the servers that are new.
void bitrate_speedtest_refresh_servers (BitrateSpeedtest *self,
                                        BitrateServerListRefreshed refreshed,
                                        gpointer user_data);
void bitrate_speedtest_set_preferred_server (BitrateSpeedtest *self, const char *base);

// A user-entered server that is not in the downloaded list. Pass NULL to forget it.
// Select it afterwards with bitrate_speedtest_set_preferred_server().
void bitrate_speedtest_set_custom_server (BitrateSpeedtest *self, const char *base);
guint bitrate_speedtest_get_n_servers (BitrateSpeedtest *self);
const char *bitrate_speedtest_get_server_name_at (BitrateSpeedtest *self, guint index);
const char *bitrate_speedtest_get_server_base_at (BitrateSpeedtest *self, guint index);

// Name of the server that was probed in the background, or NULL if none is ready.
const char *bitrate_speedtest_get_best_server (BitrateSpeedtest *self);
gboolean bitrate_speedtest_is_preloading (BitrateSpeedtest *self);
gboolean bitrate_speedtest_is_pinging (BitrateSpeedtest *self);

// Turn background probing on or off, e.g. while the window is hidden.
// A test that is already running is never touched.
void bitrate_speedtest_set_preload_enabled (BitrateSpeedtest *self, gboolean enabled);

// Save and restore the cached best server, as a "(sissssx)" variant, so it
// survives restarts. Restoring ignores anything expired or malformed.
// The caller owns the returned state.
GVariant *bitrate_speedtest_get_best_server_state (BitrateSpeedtest *self);
void bitrate_speedtest_set_best_server_state (BitrateSpeedtest *self, GVariant *state);

BitratePhase bitrate_speedtest_get_phase (BitrateSpeedtest *self);
const char *bitrate_speedtest_get_server (BitrateSpeedtest *self);

// Public IP address as reported by the server, or NULL if it could not be read.
const char *bitrate_speedtest_get_ip (BitrateSpeedtest *self);
double bitrate_speedtest_get_ping (BitrateSpeedtest *self);
double bitrate_speedtest_get_jitter (BitrateSpeedtest *self);
double bitrate_speedtest_get_download (BitrateSpeedtest *self);
double bitrate_speedtest_get_upload (BitrateSpeedtest *self);

// Payload bytes moved so far by the transfer phases (no HTTP/TLS overhead).
gint64 bitrate_speedtest_get_data_used (BitrateSpeedtest *self);

G_END_DECLS

