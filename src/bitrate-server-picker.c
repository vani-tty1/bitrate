/* bitrate-server-dialog.c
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

#include "bitrate-server-picker.h"

typedef struct
{
  GtkSearchEntry *search;
  GtkWidget *search_box;
  GtkWidget *stack;
  GtkWidget *list;
  GtkWidget *refresh_button;
  BitrateServerPicked picked;
  BitrateServersRefresh refresh;
  gpointer user_data;
} ServerDialogState;

static void
server_dialog_populate (GtkListBox *list,
                        GListModel *names,
                        guint selected)
{
  gtk_list_box_remove_all (list);

  for (guint i = 0; i < g_list_model_get_n_items (names); i++)
    {
      g_autoptr (GtkStringObject) item = g_list_model_get_item (names, i);
      GtkWidget *row = adw_action_row_new ();

      adw_preferences_row_set_title (ADW_PREFERENCES_ROW (row), gtk_string_object_get_string (item));
      adw_preferences_row_set_use_markup (ADW_PREFERENCES_ROW (row), FALSE);
      adw_action_row_set_title_lines (ADW_ACTION_ROW (row), 1);
      gtk_list_box_row_set_activatable (GTK_LIST_BOX_ROW (row), TRUE);

      if (i == selected)
        adw_action_row_add_suffix (ADW_ACTION_ROW (row),
                                   gtk_image_new_from_icon_name ("object-select-symbolic"));

      gtk_list_box_append (list, row);
    }
}

static void
server_dialog_on_copy_log_clicked (GtkButton *button,
                                   const char *error_log)
{
  gdk_clipboard_set_text (gtk_widget_get_clipboard (GTK_WIDGET (button)), error_log);
}

static void
server_dialog_show_refresh_error (AdwDialog *dialog,
                                  const char *error_log)
{
  g_autoptr (GtkBuilder) builder = NULL;
  AdwDialog *error_dialog;
  GtkTextView *log_view;
  GObject *copy_button;
  GObject *close_button;

  if (gtk_widget_get_root (GTK_WIDGET (dialog)) == NULL)
    return;

  builder = gtk_builder_new_from_resource ("/io/github/vani_tty1/bitrate/refresh-error-dialog.ui");
  error_dialog = ADW_DIALOG (gtk_builder_get_object (builder, "refresh_error_dialog"));
  log_view = GTK_TEXT_VIEW (gtk_builder_get_object (builder, "log_view"));
  copy_button = gtk_builder_get_object (builder, "copy_button");
  close_button = gtk_builder_get_object (builder, "close_button");

  gtk_text_buffer_set_text (gtk_text_view_get_buffer (log_view), error_log, -1);

  g_signal_connect_data (copy_button, "clicked",
                         G_CALLBACK (server_dialog_on_copy_log_clicked),
                         g_strdup (error_log), (GClosureNotify) g_free, 0);
  g_signal_connect_swapped (close_button, "clicked",
                            G_CALLBACK (adw_dialog_close), error_dialog);

  adw_dialog_present (error_dialog, GTK_WIDGET (dialog));
}

// the spinner replaces the whole list, search included, while the list loads
static void
server_dialog_set_loading (ServerDialogState *state,
                           gboolean loading)
{
  gtk_stack_set_visible_child_name (GTK_STACK (state->stack), loading ? "loading" : "list");
  gtk_widget_set_visible (state->search_box, !loading);
  gtk_widget_set_sensitive (state->refresh_button, !loading);
}

static void
server_dialog_on_refreshed (GListModel *names,
                            guint selected,
                            const char *error_log,
                            gpointer done_data)
{
  AdwDialog *dialog = ADW_DIALOG (done_data);
  ServerDialogState *state = g_object_get_data (G_OBJECT (dialog), "bitrate-server-state");

  // re-list before hiding the spinner, so the old list is never shown again
  if (names != NULL)
    server_dialog_populate (GTK_LIST_BOX (state->list), names, selected);

  server_dialog_set_loading (state, FALSE);

  if (names == NULL)
    server_dialog_show_refresh_error (dialog, error_log);

  g_object_unref (dialog);
}

static void
server_dialog_on_refresh_clicked (AdwDialog *dialog)
{
  ServerDialogState *state = g_object_get_data (G_OBJECT (dialog), "bitrate-server-state");

  // no point showing the fucking spinner when there is no connection to wait for
  if (!g_network_monitor_get_network_available (g_network_monitor_get_default ()))
    {
      server_dialog_show_refresh_error (dialog, "Network available: no\n"
                                                "The system reports no network connection.\n");
      return;
    }

  server_dialog_set_loading (state, TRUE);

  // the extra reference keeps the dialog alive if it is closed meanwhile
  state->refresh (server_dialog_on_refreshed, g_object_ref (dialog), state->user_data);
}

static gboolean
server_dialog_filter_row (GtkListBoxRow *row,
                          gpointer user_data)
{
  ServerDialogState *state = user_data;
  const char *text = gtk_editable_get_text (GTK_EDITABLE (state->search));
  const char *title = adw_preferences_row_get_title (ADW_PREFERENCES_ROW (row));

  if (text[0] == '\0')
    return TRUE;

  return g_str_match_string (text, title, TRUE);
}

static void
server_dialog_on_search_changed (GtkListBox *list)
{
  gtk_list_box_invalidate_filter (list);
}

// Returns a base URL with a scheme and trailing slash, or NULL if it isn't one
static char *
normalize_custom_url (const char *text)
{
  g_autofree char *stripped = g_strstrip (g_strdup (text));
  g_autofree char *url = NULL;
  g_autoptr (GUri) uri = NULL;
  const char *host;

  if (stripped[0] == '\0')
    return NULL;

  if (g_str_has_prefix (stripped, "http://") || g_str_has_prefix (stripped, "https://"))
    url = g_steal_pointer (&stripped);
  else
    url = g_strconcat ("https://", stripped, NULL);

  uri = g_uri_parse (url, G_URI_FLAGS_NONE, NULL);
  host = uri != NULL ? g_uri_get_host (uri) : NULL;
  if (host == NULL || host[0] == '\0')
    return NULL;

  if (g_str_has_suffix (url, "/"))
    return g_steal_pointer (&url);

  return g_strconcat (url, "/", NULL);
}

static void
server_dialog_on_custom_apply (AdwEntryRow *entry,
                               AdwDialog *dialog)
{
  ServerDialogState *state = g_object_get_data (G_OBJECT (dialog), "bitrate-server-state");
  g_autofree char *url = normalize_custom_url (gtk_editable_get_text (GTK_EDITABLE (entry)));

  if (url == NULL)
    {
      gtk_widget_add_css_class (GTK_WIDGET (entry), "error");
      return;
    }

  state->picked (0, url, state->user_data);
  adw_dialog_close (dialog);
}

static void
server_dialog_on_custom_changed (AdwEntryRow *entry)
{
  gtk_widget_remove_css_class (GTK_WIDGET (entry), "error");
}

static void
server_dialog_on_row_activated (GtkListBox *list,
                                GtkListBoxRow *row,
                                AdwDialog *dialog)
{
  ServerDialogState *state = g_object_get_data (G_OBJECT (dialog), "bitrate-server-state");

  state->picked (gtk_list_box_row_get_index (row), NULL, state->user_data);
  adw_dialog_close (dialog);
}

void
bitrate_show_server_dialog (GtkWindow *parent,
                            GListModel *names,
                            guint selected,
                            const char *custom_url,
                            BitrateServerPicked picked,
                            BitrateServersRefresh refresh,
                            gpointer user_data)
{
  g_autoptr (GtkBuilder) builder =
      gtk_builder_new_from_resource ("/io/github/vani_tty1/bitrate/server-picker-dialog.ui");
  ServerDialogState *state = g_new0 (ServerDialogState, 1);
  AdwDialog *dialog = ADW_DIALOG (gtk_builder_get_object (builder, "server_dialog"));
  GObject *custom_row = gtk_builder_get_object (builder, "custom_row");

  state->picked = picked;
  state->refresh = refresh;
  state->user_data = user_data;
  state->search = GTK_SEARCH_ENTRY (gtk_builder_get_object (builder, "search"));
  state->search_box = GTK_WIDGET (gtk_builder_get_object (builder, "search_box"));
  state->stack = GTK_WIDGET (gtk_builder_get_object (builder, "stack"));
  state->list = GTK_WIDGET (gtk_builder_get_object (builder, "server_list"));
  state->refresh_button = GTK_WIDGET (gtk_builder_get_object (builder, "refresh_button"));

  server_dialog_populate (GTK_LIST_BOX (state->list), names, selected);
  gtk_list_box_set_filter_func (GTK_LIST_BOX (state->list), server_dialog_filter_row, state, NULL);

  if (custom_url != NULL)
    gtk_editable_set_text (GTK_EDITABLE (custom_row), custom_url);

  g_signal_connect_swapped (state->search, "search-changed",
                            G_CALLBACK (server_dialog_on_search_changed), state->list);
  g_signal_connect (custom_row, "apply",
                    G_CALLBACK (server_dialog_on_custom_apply), dialog);
  g_signal_connect (custom_row, "changed",
                    G_CALLBACK (server_dialog_on_custom_changed), NULL);
  g_signal_connect_swapped (state->refresh_button, "clicked",
                            G_CALLBACK (server_dialog_on_refresh_clicked), dialog);
  g_signal_connect (state->list, "row-activated",
                    G_CALLBACK (server_dialog_on_row_activated), dialog);
  g_object_set_data_full (G_OBJECT (dialog), "bitrate-server-state", state, g_free);

  adw_dialog_present (dialog, GTK_WIDGET (parent));
}
