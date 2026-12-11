/* bitrate-preferences-dialog.c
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

#include "bitrate-preferences-dialog.h"
#include <adwaita.h>
#include <glib/gi18n.h>

// Mbit/s values, in the same order as the rows in preferences-dialog.blp
static const int gauge_presets[] = { 100, 500, 1000, 2500, 10000 };

static guint
gauge_preset_index (int mbps)
{
  for (guint i = 0; i < G_N_ELEMENTS (gauge_presets); i++)
    {
      if (gauge_presets[i] == mbps)
        return i;
    }

  return 2;
}

static void
on_gauge_selected (AdwComboRow *row, GParamSpec *pspec, GSettings *settings)
{
  guint selected = adw_combo_row_get_selected (row);

  if (selected < G_N_ELEMENTS (gauge_presets))
    g_settings_set_int (settings, "gauge-max", gauge_presets[selected]);
}

static void
on_skip_changed (GSettings *settings, const char *key, gpointer user_data)
{
  gboolean is_download = g_strcmp0 (key, "skip-download") == 0;

  // never allow both, turn the other one off
  if (g_settings_get_boolean (settings, "skip-download") &&
      g_settings_get_boolean (settings, "skip-upload"))
    g_settings_set_boolean (settings, is_download ? "skip-upload" : "skip-download", FALSE);
}

void
bitrate_show_preferences_dialog (GtkWindow *parent)
{
  GtkBuilder *builder;
  AdwDialog *dialog;
  GtkWidget *gauge_row;
  GtkWidget *duration_row;
  GtkWidget *skip_download_row;
  GtkWidget *skip_upload_row;
  GSettings *settings;

  builder = gtk_builder_new_from_resource ("/io/github/vani_tty1/bitrate/preferences-dialog.ui");
  dialog = ADW_DIALOG (gtk_builder_get_object (builder, "preferences_dialog"));

  settings = g_settings_new ("io.github.vani_tty1.bitrate");

  gauge_row = GTK_WIDGET (gtk_builder_get_object (builder, "gauge_row"));
  adw_combo_row_set_selected (ADW_COMBO_ROW (gauge_row),
                              gauge_preset_index (g_settings_get_int (settings, "gauge-max")));
  g_signal_connect (gauge_row, "notify::selected", G_CALLBACK (on_gauge_selected), settings);

  duration_row = GTK_WIDGET (gtk_builder_get_object (builder, "duration_row"));
  g_settings_bind (settings, "test-duration", duration_row, "value", G_SETTINGS_BIND_DEFAULT);

  skip_download_row = GTK_WIDGET (gtk_builder_get_object (builder, "skip_download_row"));
  skip_upload_row = GTK_WIDGET (gtk_builder_get_object (builder, "skip_upload_row"));
  g_settings_bind (settings, "skip-download", skip_download_row, "active", G_SETTINGS_BIND_DEFAULT);
  g_settings_bind (settings, "skip-upload", skip_upload_row, "active", G_SETTINGS_BIND_DEFAULT);
  g_signal_connect (settings, "changed::skip-download", G_CALLBACK (on_skip_changed), NULL);
  g_signal_connect (settings, "changed::skip-upload", G_CALLBACK (on_skip_changed), NULL);

  g_object_set_data_full (G_OBJECT (dialog), "bitrate-preferences-settings",
                          settings, g_object_unref);

  adw_dialog_present (dialog, GTK_WIDGET (parent));
  g_object_unref (builder);
}
