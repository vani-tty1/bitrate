/* bitrate-window.c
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

#include <glib/gi18n.h>

#include "bitrate-format.h"
#include "bitrate-gauge.h"
#include "bitrate-history.h"
#include "bitrate-server-picker.h"
#include "bitrate-speedtest.h"
#include "bitrate-trends.h"
#include "bitrate-window.h"

struct _BitrateWindow
{
  AdwApplicationWindow parent_instance;

  GtkLabel *server_label;
  AdwSpinner *server_spinner;
  GtkDrawingArea *gauge;
  GtkLabel *speed_label;
  GtkLabel *unit_label;
  GtkLabel *phase_label;
  GtkButton *start_button;
  GtkLabel *download_value;
  GtkLabel *upload_value;
  GtkLabel *ping_value;
  GtkLabel *jitter_value;
  GtkStack *history_stack;
  GtkListBox *history_list;
  GtkWidget *trends_box;
  GtkDrawingArea *trends_area;
  AdwToggleGroup *trend_metric;
  AdwActionRow *server_row;

  BitrateGauge *speed_gauge;
  BitrateTrends *trends;
  BitrateHistory *history;
  GSettings *settings;
  GtkStringList *server_names;
  guint server_selected;
  char *custom_server;
  BitrateSpeedtest *test;
};

typedef struct
{
  BitrateWindow *window;
  BitrateServersRefreshed done;
  gpointer done_data;
} ServerRefreshRequest;

G_DEFINE_FINAL_TYPE (BitrateWindow, bitrate_window, ADW_TYPE_APPLICATION_WINDOW)

static void
on_history_row_activated (BitrateWindow *self,
                          GtkListBoxRow *row)
{
  bitrate_history_show_details (self->history, row);
}

static void
on_trend_metric_changed (BitrateWindow *self)
{
  const char *name = adw_toggle_group_get_active_name (self->trend_metric);

  // also fires while the template is built, before the chart exists
  if (self->trends == NULL)
    return;

  bitrate_trends_set_metric (self->trends,
                             g_strcmp0 (name, "ping") == 0 ? BITRATE_TREND_PING
                                                           : BITRATE_TREND_SPEED);
}

static void
on_clear_clicked (BitrateWindow *self)
{
  bitrate_history_confirm_clear (self->history);
}

static void
on_export_clicked (BitrateWindow *self)
{
  bitrate_history_export (self->history);
}

static const char *
selected_server_base (BitrateWindow *self)
{
  if (self->custom_server != NULL)
    return self->custom_server;

  if (self->server_selected == 0)
    return NULL;

  return bitrate_speedtest_get_server_base_at (self->test, self->server_selected - 1);
}

static gboolean
is_fetching_servers (BitrateWindow *self)
{
  return bitrate_speedtest_is_loading_servers (self->test) ||
         bitrate_speedtest_is_preloading (self->test);
}

static void
update_ready_server_label (BitrateWindow *self)
{
  const char *name;

  if (self->custom_server != NULL)
    name = self->custom_server;
  else if (self->server_selected != 0)
    name = bitrate_speedtest_get_server_name_at (self->test, self->server_selected - 1);
  else
    name = bitrate_speedtest_get_best_server (self->test);

  if (name == NULL && is_fetching_servers (self))
    name = _ ("Loading servers...");

  gtk_label_set_label (self->server_label, name != NULL ? name : "");
}

// the spinner only shows while the test is idle, so it never sits next to
// the server of a running or finished test
static void
update_preload_spinner (BitrateWindow *self)
{
  gtk_widget_set_visible (GTK_WIDGET (self->server_spinner),
                          is_fetching_servers (self) &&
                              bitrate_speedtest_get_phase (self->test) == BITRATE_PHASE_IDLE);
}

// Start waits for the servers, Stop always works
static void
update_start_button (BitrateWindow *self)
{
  BitratePhase phase = bitrate_speedtest_get_phase (self->test);
  gboolean can_start_test = phase == BITRATE_PHASE_IDLE ||
                            phase == BITRATE_PHASE_DONE ||
                            phase == BITRATE_PHASE_FAILED;

  gtk_widget_set_sensitive (GTK_WIDGET (self->start_button),
                            !can_start_test ||
                                !bitrate_speedtest_is_loading_servers (self->test));
}

static void
update_server_row (BitrateWindow *self)
{
  const char *name = self->custom_server != NULL
                         ? self->custom_server
                         : gtk_string_list_get_string (self->server_names, self->server_selected);

  adw_action_row_set_subtitle (self->server_row, name != NULL ? name : "");
}

static void
on_server_picked (guint index,
                  const char *custom_url,
                  gpointer user_data)
{
  BitrateWindow *self = BITRATE_WINDOW (user_data);
  const char *base;

  g_clear_pointer (&self->custom_server, g_free);
  self->custom_server = g_strdup (custom_url);
  bitrate_speedtest_set_custom_server (self->test, custom_url);

  self->server_selected = index;
  update_server_row (self);

  base = selected_server_base (self);
  bitrate_speedtest_set_preferred_server (self->test, base);
  g_settings_set_string (self->settings, "server",
                         custom_url == NULL && base != NULL ? base : "");
  g_settings_set_string (self->settings, "custom-server",
                         custom_url != NULL ? custom_url : "");
  update_ready_server_label (self);
}

// a typed-in server is not in the list, so no row is marked as chosen
static guint
selected_server_row (BitrateWindow *self)
{
  return self->custom_server != NULL ? G_MAXUINT : self->server_selected;
}

static void
finish_server_refresh (ServerRefreshRequest *request,
                       const char *error_log)
{
  BitrateWindow *self = request->window;

  request->done (error_log == NULL ? G_LIST_MODEL (self->server_names) : NULL,
                 selected_server_row (self), error_log, request->done_data);

  g_object_unref (self);
  g_free (request);
}

static void
on_refresh_progressed (BitrateSpeedtest *test,
                       ServerRefreshRequest *request)
{
  if (is_fetching_servers (request->window) || bitrate_speedtest_is_pinging (test))
    return;

  g_signal_handlers_disconnect_by_data (test, request);
  finish_server_refresh (request, NULL);
}

static void
on_server_list_refreshed (const char *error_log,
                          gpointer user_data)
{
  ServerRefreshRequest *request = user_data;
  BitrateSpeedtest *test = request->window->test;

  if (error_log != NULL)
    {
      finish_server_refresh (request, error_log);
      return;
    }

  // keep the picker loading until the probes and the ping end
  g_signal_connect (test, "preload-changed", G_CALLBACK (on_refresh_progressed), request);
  g_signal_connect (test, "ping-finished", G_CALLBACK (on_refresh_progressed), request);

  // there may be nothing to wait for
  on_refresh_progressed (test, request);
}

static void
on_server_refresh_requested (BitrateServersRefreshed done,
                             gpointer done_data,
                             gpointer user_data)
{
  ServerRefreshRequest *request = g_new0 (ServerRefreshRequest, 1);
  BitrateWindow *self = BITRATE_WINDOW (user_data);

  request->window = g_object_ref (self);
  request->done = done;
  request->done_data = done_data;

  bitrate_speedtest_refresh_servers (self->test, on_server_list_refreshed, request);
}

static void
on_server_row_activated (BitrateWindow *self)
{
  bitrate_show_server_dialog (GTK_WINDOW (self), G_LIST_MODEL (self->server_names),
                              selected_server_row (self),
                              self->custom_server,
                              on_server_picked, on_server_refresh_requested, self);
}

static void
on_best_server_changed (BitrateSpeedtest *test,
                        BitrateWindow *self)
{
  g_autoptr (GVariant) state = bitrate_speedtest_get_best_server_state (test);

  // remember it for the next launch
  if (state != NULL)
    g_settings_set_value (self->settings, "best-server", state);

  if (bitrate_speedtest_get_phase (test) == BITRATE_PHASE_IDLE)
    update_ready_server_label (self);
}

static void
on_preload_changed (BitrateSpeedtest *test,
                    BitrateWindow *self)
{
  if (bitrate_speedtest_get_phase (test) == BITRATE_PHASE_IDLE)
    update_ready_server_label (self);

  update_preload_spinner (self);
  update_start_button (self);
}

static void
on_servers_changed (BitrateSpeedtest *test,
                    BitrateWindow *self)
{
  g_autofree char *saved_server = g_settings_get_string (self->settings, "server");
  g_autoptr (GtkStringList) model = gtk_string_list_new (NULL);
  guint selected = 0;

  gtk_string_list_append (model, _ ("Automatic"));

  for (guint i = 0; i < bitrate_speedtest_get_n_servers (test); i++)
    {
      gtk_string_list_append (model, bitrate_speedtest_get_server_name_at (test, i));

      if (g_strcmp0 (bitrate_speedtest_get_server_base_at (test, i), saved_server) == 0)
        selected = i + 1;
    }

  g_clear_object (&self->server_names);
  self->server_names = g_steal_pointer (&model);
  self->server_selected = selected;
  update_server_row (self);

  bitrate_speedtest_set_preferred_server (test, selected_server_base (self));
}

static void
set_live_value (BitrateWindow *self,
                double value)
{
  g_autofree char *text = NULL;

  if (value >= 1000.0)
    text = g_strdup_printf ("%.2f", value / 1000.0);
  else if (value >= 100.0)
    text = g_strdup_printf ("%.0f", value);
  else
    text = g_strdup_printf ("%.1f", value);

  gtk_label_set_label (self->speed_label, text);
  gtk_label_set_label (self->unit_label,
                       value >= 1000.0 ? _ ("Gbit/s") : _ ("Mbit/s"));
  bitrate_gauge_set_speed (self->speed_gauge, value);
}

// a skipped phase has no result
static char *
format_mbps_or_dash (double mbps)
{
  return mbps > 0 ? bitrate_format_mbps (mbps) : g_strdup ("—");
}

static void
notify_finished (BitrateWindow *self)
{
  GApplication *app = G_APPLICATION (gtk_window_get_application (GTK_WINDOW (self)));
  g_autoptr (GNotification) notification = NULL;
  g_autofree char *d = NULL;
  g_autofree char *u = NULL;
  g_autofree char *p = NULL;
  g_autofree char *body = NULL;

  // no point notifying someone who is looking at the window,
  // unless we want to annoy people hehehehe
  if (app == NULL || gtk_window_is_active (GTK_WINDOW (self)))
    return;

  d = format_mbps_or_dash (bitrate_speedtest_get_download (self->test));
  u = format_mbps_or_dash (bitrate_speedtest_get_upload (self->test));
  p = bitrate_format_ms (bitrate_speedtest_get_ping (self->test), TRUE);
  body = g_strdup_printf (_ ("Download %s · Upload %s · Ping %s"), d, u, p);

  notification = g_notification_new (_ ("Speed Test Complete"));
  g_notification_set_body (notification, body);
  g_notification_set_default_action (notification, "app.show-window");

  // a new result replaces the old notification instead of stacking
  g_application_send_notification (app, "test-finished", notification);
}

static void
on_phase_changed (BitrateSpeedtest *test,
                  int phase,
                  BitrateWindow *self)
{
  const char *status = NULL;
  const char *button = _ ("Stop");

  switch ((BitratePhase) phase)
    {
    case BITRATE_PHASE_SERVER:
      status = _ ("Finding the best server…");
      break;
    case BITRATE_PHASE_PING:
      status = _ ("Starting test…");
      if (bitrate_speedtest_get_server (test) != NULL)
        gtk_label_set_label (self->server_label,
                             bitrate_speedtest_get_server (test));
      break;
    case BITRATE_PHASE_DOWNLOAD:
      status = _ ("Testing download speed…");
      if (bitrate_speedtest_get_server (test) != NULL)
        gtk_label_set_label (self->server_label,
                             bitrate_speedtest_get_server (test));
      gtk_label_set_label (self->speed_label, "0");
      gtk_label_set_label (self->unit_label, _ ("Mbit/s"));
      bitrate_gauge_set_color (self->speed_gauge, NULL);
      bitrate_gauge_reset (self->speed_gauge);
      break;
    case BITRATE_PHASE_UPLOAD:
      status = _ ("Testing upload speed…");
      bitrate_gauge_set_color (self->speed_gauge, "#9141AC");
      gtk_label_set_label (self->speed_label, "0");
      bitrate_gauge_reset (self->speed_gauge);
      {
        g_autofree char *d = format_mbps_or_dash (bitrate_speedtest_get_download (test));

        gtk_label_set_label (self->download_value, d);
      }
      break;
    case BITRATE_PHASE_DONE:
      {
        g_autofree char *d = format_mbps_or_dash (bitrate_speedtest_get_download (test));
        g_autofree char *u = format_mbps_or_dash (bitrate_speedtest_get_upload (test));

        gtk_label_set_label (self->download_value, d);
        gtk_label_set_label (self->upload_value, u);
      }
      bitrate_history_add_result (self->history, self->test);
      notify_finished (self);
      status = _ ("Test complete");
      button = _ ("Test Again");
      bitrate_gauge_reset (self->speed_gauge);
      break;
    case BITRATE_PHASE_FAILED:
      button = _ ("Try Again");
      break;
    case BITRATE_PHASE_IDLE:
      status = _ ("Test cancelled");
      button = _ ("Start");
      gtk_label_set_label (self->speed_label, "0");
      gtk_label_set_label (self->unit_label, _ ("Mbit/s"));
      bitrate_gauge_reset (self->speed_gauge);
      break;
    default:
      g_assert_not_reached ();
    }

  if (status != NULL)
    gtk_label_set_label (self->phase_label, status);

  gtk_button_set_label (self->start_button, button);
  update_preload_spinner (self);
  update_start_button (self);

  gtk_widget_set_sensitive (GTK_WIDGET (self->server_row),
                            (BitratePhase) phase == BITRATE_PHASE_DONE ||
                                (BitratePhase) phase == BITRATE_PHASE_FAILED ||
                                (BitratePhase) phase == BITRATE_PHASE_IDLE);

  if ((BitratePhase) phase == BITRATE_PHASE_DONE ||
      (BitratePhase) phase == BITRATE_PHASE_FAILED ||
      (BitratePhase) phase == BITRATE_PHASE_IDLE)
    {
      gtk_widget_remove_css_class (GTK_WIDGET (self->start_button), "destructive-action");
      gtk_widget_add_css_class (GTK_WIDGET (self->start_button), "suggested-action");
    }
  else
    {
      gtk_widget_remove_css_class (GTK_WIDGET (self->start_button), "suggested-action");
      gtk_widget_add_css_class (GTK_WIDGET (self->start_button), "destructive-action");
    }
}

static void
on_progress (BitrateSpeedtest *test,
             int phase,
             double value,
             BitrateWindow *self)
{
  set_live_value (self, value);
}

static void
on_ping_finished (BitrateSpeedtest *test,
                  BitrateWindow *self)
{
  g_autofree char *p = bitrate_format_ms (bitrate_speedtest_get_ping (test), TRUE);
  g_autofree char *j = g_strdup_printf (_ ("%.1f ms"),
                                        bitrate_speedtest_get_jitter (test));

  // a ping measured before Start is not shown, only the one of a running test
  if (bitrate_speedtest_get_phase (test) == BITRATE_PHASE_IDLE ||
      bitrate_speedtest_get_phase (test) == BITRATE_PHASE_DONE ||
      bitrate_speedtest_get_phase (test) == BITRATE_PHASE_FAILED)
    return;

  gtk_label_set_label (self->ping_value, p);
  gtk_label_set_label (self->jitter_value, j);
}

static void
on_failed (BitrateSpeedtest *test,
           const char *message,
           BitrateWindow *self)
{
  gtk_label_set_label (self->phase_label, message);
  gtk_label_set_label (self->server_label, _ ("Test failed"));
  bitrate_gauge_reset (self->speed_gauge);
}

static void
bitrate_window_run_test (BitrateWindow *self)
{
  gtk_label_set_label (self->download_value, "—");
  gtk_label_set_label (self->upload_value, "—");
  gtk_label_set_label (self->ping_value, "—");
  gtk_label_set_label (self->jitter_value, "—");
  g_application_withdraw_notification (G_APPLICATION (gtk_window_get_application (GTK_WINDOW (self))),
                                       "test-finished");
  bitrate_speedtest_set_test_duration (self->test,
                                       g_settings_get_int (self->settings, "test-duration"));
  bitrate_speedtest_set_skip_phases (self->test,
                                     g_settings_get_boolean (self->settings, "skip-download"),
                                     g_settings_get_boolean (self->settings, "skip-upload"));
  bitrate_speedtest_start (self->test);
}

static void
on_metered_response (AdwAlertDialog *dialog,
                     const char *response,
                     BitrateWindow *self)
{
  if (g_strcmp0 (response, "continue") == 0)
    bitrate_window_run_test (self);
}

static GtkWidget *
bitrate_window_build_metered_content (void)
{
  GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
  GtkWidget *icon = gtk_image_new_from_icon_name ("dialog-warning-symbolic");
  GtkWidget *heading = gtk_label_new (_ ("Metered Connection"));
  GtkWidget *body = gtk_label_new (_ ("You are on a metered network. A speed test can use a lot of data!"));

  gtk_image_set_pixel_size (GTK_IMAGE (icon), 48);
  gtk_widget_add_css_class (icon, "warning");
  gtk_widget_add_css_class (heading, "title-2");
  gtk_label_set_wrap (GTK_LABEL (body), TRUE);
  gtk_label_set_justify (GTK_LABEL (body), GTK_JUSTIFY_CENTER);

  gtk_box_append (GTK_BOX (box), icon);
  gtk_box_append (GTK_BOX (box), heading);
  gtk_box_append (GTK_BOX (box), body);
  return box;
}

static void
bitrate_window_warn_metered (BitrateWindow *self)
{
  AdwDialog *dialog = adw_alert_dialog_new (NULL, NULL);

  adw_alert_dialog_set_extra_child (ADW_ALERT_DIALOG (dialog),
                                    bitrate_window_build_metered_content ());
  adw_alert_dialog_add_responses (ADW_ALERT_DIALOG (dialog),
                                  "cancel", _ ("_Cancel"),
                                  "continue", _ ("_Continue"),
                                  NULL);
  adw_alert_dialog_set_response_appearance (ADW_ALERT_DIALOG (dialog),
                                            "continue",
                                            ADW_RESPONSE_DESTRUCTIVE);
  adw_alert_dialog_set_default_response (ADW_ALERT_DIALOG (dialog), "cancel");
  adw_alert_dialog_set_close_response (ADW_ALERT_DIALOG (dialog), "cancel");
  g_signal_connect_object (dialog, "response",
                           G_CALLBACK (on_metered_response), self, 0);
  adw_dialog_present (dialog, GTK_WIDGET (self));
}

static void
on_start_clicked (BitrateWindow *self)
{
  switch (bitrate_speedtest_get_phase (self->test))
    {
    case BITRATE_PHASE_SERVER:
    case BITRATE_PHASE_PING:
    case BITRATE_PHASE_DOWNLOAD:
    case BITRATE_PHASE_UPLOAD:
      bitrate_speedtest_cancel (self->test);
      break;
    case BITRATE_PHASE_IDLE:
    case BITRATE_PHASE_DONE:
    case BITRATE_PHASE_FAILED:
      if (g_network_monitor_get_network_metered (g_network_monitor_get_default ()))
        bitrate_window_warn_metered (self);
      else
        bitrate_window_run_test (self);
      break;
    default:
      g_assert_not_reached ();
    }
}

// no background probing while the window is hidden
static void
on_suspended_changed (GObject *object,
                      GParamSpec *pspec,
                      BitrateWindow *self)
{
  bitrate_speedtest_set_preload_enabled (self->test,
                                         !gtk_window_is_suspended (GTK_WINDOW (self)));
}

static void
bitrate_window_dispose (GObject *object)
{
  BitrateWindow *self = BITRATE_WINDOW (object);

  if (self->test != NULL)
    {
      bitrate_speedtest_cancel (self->test);
      g_signal_handlers_disconnect_by_data (self->test, self);
      g_clear_object (&self->test);
    }
  g_clear_pointer (&self->speed_gauge, bitrate_gauge_free);
  g_clear_pointer (&self->history, bitrate_history_free);
  g_clear_pointer (&self->trends, bitrate_trends_free);
  g_clear_object (&self->settings);
  g_clear_object (&self->server_names);
  g_clear_pointer (&self->custom_server, g_free);

  G_OBJECT_CLASS (bitrate_window_parent_class)->dispose (object);
}

static void
bitrate_window_class_init (BitrateWindowClass *klass)
{
  GObjectClass *object_class = G_OBJECT_CLASS (klass);
  GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

  object_class->dispose = bitrate_window_dispose;

  gtk_widget_class_set_template_from_resource (widget_class, "/io/github/vani_tty1/bitrate/bitrate-window.ui");
  gtk_widget_class_bind_template_child (widget_class, BitrateWindow, server_label);
  gtk_widget_class_bind_template_child (widget_class, BitrateWindow, server_spinner);
  gtk_widget_class_bind_template_child (widget_class, BitrateWindow, gauge);
  gtk_widget_class_bind_template_child (widget_class, BitrateWindow, speed_label);
  gtk_widget_class_bind_template_child (widget_class, BitrateWindow, unit_label);
  gtk_widget_class_bind_template_child (widget_class, BitrateWindow, phase_label);
  gtk_widget_class_bind_template_child (widget_class, BitrateWindow, start_button);
  gtk_widget_class_bind_template_child (widget_class, BitrateWindow, download_value);
  gtk_widget_class_bind_template_child (widget_class, BitrateWindow, upload_value);
  gtk_widget_class_bind_template_child (widget_class, BitrateWindow, ping_value);
  gtk_widget_class_bind_template_child (widget_class, BitrateWindow, jitter_value);
  gtk_widget_class_bind_template_child (widget_class, BitrateWindow, history_stack);
  gtk_widget_class_bind_template_child (widget_class, BitrateWindow, history_list);
  gtk_widget_class_bind_template_child (widget_class, BitrateWindow, trends_box);
  gtk_widget_class_bind_template_child (widget_class, BitrateWindow, trends_area);
  gtk_widget_class_bind_template_child (widget_class, BitrateWindow, trend_metric);
  gtk_widget_class_bind_template_child (widget_class, BitrateWindow, server_row);
  gtk_widget_class_bind_template_callback (widget_class, on_start_clicked);
  gtk_widget_class_bind_template_callback (widget_class, on_server_row_activated);
  gtk_widget_class_bind_template_callback (widget_class, on_export_clicked);
  gtk_widget_class_bind_template_callback (widget_class, on_clear_clicked);
  gtk_widget_class_bind_template_callback (widget_class, on_history_row_activated);
  gtk_widget_class_bind_template_callback (widget_class, on_trend_metric_changed);
}

static void
bitrate_window_init (BitrateWindow *self)
{
  PangoAttrList *big = pango_attr_list_new ();

  self->server_names = gtk_string_list_new (NULL);
  gtk_string_list_append (self->server_names, _ ("Automatic"));

  gtk_widget_init_template (GTK_WIDGET (self));

  self->settings = g_settings_new ("io.github.vani_tty1.bitrate");
  self->speed_gauge = bitrate_gauge_new (self->gauge, self->settings);
  self->trends = bitrate_trends_new (self->trends_box, self->trends_area);
  self->history = bitrate_history_new (GTK_WINDOW (self), self->history_list,
                                       self->history_stack, self->trends);

  if (g_str_has_suffix (APP_ID, ".Devel"))
    gtk_widget_add_css_class (GTK_WIDGET (self), "devel");

  // the big goofy number in the middle of the gauge
  pango_attr_list_insert (big, pango_attr_scale_new (4.2));
  pango_attr_list_insert (big, pango_attr_weight_new (PANGO_WEIGHT_BOLD));
  gtk_label_set_attributes (self->speed_label, big);
  pango_attr_list_unref (big);

  bitrate_history_load (self->history);

  self->test = bitrate_speedtest_new ();
  g_signal_connect (self->test, "phase-changed", G_CALLBACK (on_phase_changed), self);
  g_signal_connect (self->test, "progress", G_CALLBACK (on_progress), self);
  g_signal_connect (self->test, "ping-finished", G_CALLBACK (on_ping_finished), self);
  g_signal_connect (self->test, "failed", G_CALLBACK (on_failed), self);
  g_signal_connect (self->test, "servers-changed", G_CALLBACK (on_servers_changed), self);
  g_signal_connect (self->test, "best-server-changed", G_CALLBACK (on_best_server_changed), self);
  g_signal_connect (self->test, "preload-changed", G_CALLBACK (on_preload_changed), self);
  g_signal_connect_object (self, "notify::suspended", G_CALLBACK (on_suspended_changed), self, 0);

  {
    g_autoptr (GVariant) cached = g_settings_get_value (self->settings, "best-server");

    bitrate_speedtest_set_best_server_state (self->test, cached);
    update_ready_server_label (self);
  }

  {
    g_autofree char *saved_server = g_settings_get_string (self->settings, "server");
    g_autofree char *saved_custom_server = g_settings_get_string (self->settings, "custom-server");

    if (saved_custom_server[0] != '\0')
      {
        self->custom_server = g_steal_pointer (&saved_custom_server);
        bitrate_speedtest_set_custom_server (self->test, self->custom_server);
        bitrate_speedtest_set_preferred_server (self->test, self->custom_server);
        update_server_row (self);
        update_ready_server_label (self);
      }
    else
      {
        bitrate_speedtest_set_preferred_server (self->test, saved_server);
      }
  }

  bitrate_speedtest_load_servers (self->test);
}

