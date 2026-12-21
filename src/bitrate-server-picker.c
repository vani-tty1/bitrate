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
#include <glib/gi18n.h>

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
  AdwDialog *error_dialog;
  GtkWidget *content;
  GtkWidget *icon;
  GtkWidget *title;
  GtkWidget *message;
  GtkWidget *scroller;
  GtkWidget *log_view;
  GtkWidget *buttons;
  GtkWidget *copy_button;
  GtkWidget *close_button;

  if (gtk_widget_get_root (GTK_WIDGET (dialog)) == NULL)
    return;

  error_dialog = adw_dialog_new ();
  content = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
  icon = gtk_image_new_from_icon_name ("dialog-warning-symbolic");
  title = gtk_label_new (_ ("Could not refresh servers"));
  message = gtk_label_new (_ ("The server list could not be downloaded. Check your connection."));
  scroller = gtk_scrolled_window_new ();
  log_view = gtk_text_view_new ();
  buttons = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 12);
  copy_button = gtk_button_new_with_mnemonic (_ ("Copy _Log"));
  close_button = gtk_button_new_with_mnemonic (_ ("_Close"));

  gtk_image_set_pixel_size (GTK_IMAGE (icon), 48);
  gtk_widget_add_css_class (icon, "warning");

  gtk_widget_add_css_class (title, "title-2");
  gtk_label_set_wrap (GTK_LABEL (title), TRUE);
  gtk_label_set_justify (GTK_LABEL (title), GTK_JUSTIFY_CENTER);

  gtk_label_set_wrap (GTK_LABEL (message), TRUE);
  gtk_label_set_justify (GTK_LABEL (message), GTK_JUSTIFY_CENTER);

  gtk_text_view_set_editable (GTK_TEXT_VIEW (log_view), FALSE);
  gtk_text_view_set_cursor_visible (GTK_TEXT_VIEW (log_view), FALSE);
  gtk_text_view_set_monospace (GTK_TEXT_VIEW (log_view), TRUE);
  gtk_text_view_set_wrap_mode (GTK_TEXT_VIEW (log_view), GTK_WRAP_WORD_CHAR);
  gtk_text_view_set_top_margin (GTK_TEXT_VIEW (log_view), 8);
  gtk_text_view_set_bottom_margin (GTK_TEXT_VIEW (log_view), 8);
  gtk_text_view_set_left_margin (GTK_TEXT_VIEW (log_view), 8);
  gtk_text_view_set_right_margin (GTK_TEXT_VIEW (log_view), 8);
  gtk_text_buffer_set_text (gtk_text_view_get_buffer (GTK_TEXT_VIEW (log_view)), error_log, -1);

  gtk_widget_add_css_class (scroller, "card");
  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroller), log_view);
  gtk_scrolled_window_set_min_content_height (GTK_SCROLLED_WINDOW (scroller), 140);

  gtk_widget_add_css_class (copy_button, "pill");
  gtk_widget_add_css_class (close_button, "pill");
  gtk_box_set_homogeneous (GTK_BOX (buttons), TRUE);
  gtk_box_append (GTK_BOX (buttons), copy_button);
  gtk_box_append (GTK_BOX (buttons), close_button);

  gtk_widget_set_margin_top (content, 24);
  gtk_widget_set_margin_bottom (content, 24);
  gtk_widget_set_margin_start (content, 24);
  gtk_widget_set_margin_end (content, 24);
  gtk_box_append (GTK_BOX (content), icon);
  gtk_box_append (GTK_BOX (content), title);
  gtk_box_append (GTK_BOX (content), message);
  gtk_box_append (GTK_BOX (content), scroller);
  gtk_box_append (GTK_BOX (content), buttons);

  g_signal_connect_data (copy_button, "clicked",
                         G_CALLBACK (server_dialog_on_copy_log_clicked),
                         g_strdup (error_log), (GClosureNotify) g_free, 0);
  g_signal_connect_swapped (close_button, "clicked",
                            G_CALLBACK (adw_dialog_close), error_dialog);

  adw_dialog_set_content_width (error_dialog, 400);
  adw_dialog_set_follows_content_size (error_dialog, TRUE);
  adw_dialog_set_default_widget (error_dialog, close_button);
  adw_dialog_set_child (error_dialog, content);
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

  // on failure the old list is still shown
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
  ServerDialogState *state = g_new0 (ServerDialogState, 1);
  AdwDialog *dialog = adw_dialog_new ();
  GtkWidget *toolbar = adw_toolbar_view_new ();
  GtkWidget *scroller = gtk_scrolled_window_new ();
  GtkWidget *list = gtk_list_box_new ();
  GtkWidget *custom_list = gtk_list_box_new ();
  GtkWidget *custom_row = adw_entry_row_new ();
  GtkWidget *content = gtk_box_new (GTK_ORIENTATION_VERTICAL, 12);
  GtkWidget *search = gtk_search_entry_new ();
  GtkWidget *search_box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget *header = adw_header_bar_new ();
  GtkWidget *refresh_button = gtk_button_new_from_icon_name ("view-refresh-symbolic");
  GtkWidget *stack = gtk_stack_new ();
  GtkWidget *spinner = adw_spinner_new ();

  state->picked = picked;
  state->refresh = refresh;
  state->user_data = user_data;
  state->search = GTK_SEARCH_ENTRY (search);
  state->search_box = search_box;
  state->stack = stack;
  state->list = list;
  state->refresh_button = refresh_button;

  server_dialog_populate (GTK_LIST_BOX (list), names, selected);

  gtk_widget_set_tooltip_text (refresh_button, _ ("Refresh Servers"));
  adw_header_bar_pack_start (ADW_HEADER_BAR (header), refresh_button);

  gtk_widget_set_halign (spinner, GTK_ALIGN_CENTER);
  gtk_widget_set_valign (spinner, GTK_ALIGN_CENTER);
  gtk_widget_set_size_request (spinner, 48, 48);

  adw_preferences_row_set_title (ADW_PREFERENCES_ROW (custom_row), _ ("Custom server URL"));
  adw_entry_row_set_show_apply_button (ADW_ENTRY_ROW (custom_row), TRUE);
  if (custom_url != NULL)
    gtk_editable_set_text (GTK_EDITABLE (custom_row), custom_url);

  gtk_widget_add_css_class (custom_list, "boxed-list");
  gtk_list_box_set_selection_mode (GTK_LIST_BOX (custom_list), GTK_SELECTION_NONE);
  gtk_list_box_append (GTK_LIST_BOX (custom_list), custom_row);

  gtk_widget_add_css_class (list, "boxed-list");
  gtk_widget_set_valign (list, GTK_ALIGN_START);
  gtk_list_box_set_selection_mode (GTK_LIST_BOX (list), GTK_SELECTION_NONE);
  gtk_list_box_set_filter_func (GTK_LIST_BOX (list), server_dialog_filter_row, state, NULL);

  gtk_search_entry_set_placeholder_text (GTK_SEARCH_ENTRY (search), _ ("Search servers"));
  gtk_widget_set_margin_start (search, 12);
  gtk_widget_set_margin_end (search, 12);
  gtk_widget_set_margin_bottom (search, 6);
  gtk_box_append (GTK_BOX (search_box), search);

  gtk_widget_set_margin_top (content, 12);
  gtk_widget_set_margin_bottom (content, 12);
  gtk_widget_set_margin_start (content, 12);
  gtk_widget_set_margin_end (content, 12);
  gtk_box_append (GTK_BOX (content), custom_list);
  gtk_box_append (GTK_BOX (content), list);

  gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (scroller), content);
  gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (scroller),
                                  GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_widget_set_vexpand (scroller, TRUE);

  gtk_stack_add_named (GTK_STACK (stack), scroller, "list");
  gtk_stack_add_named (GTK_STACK (stack), spinner, "loading");

  adw_toolbar_view_add_top_bar (ADW_TOOLBAR_VIEW (toolbar), header);
  adw_toolbar_view_add_top_bar (ADW_TOOLBAR_VIEW (toolbar), search_box);
  adw_toolbar_view_set_content (ADW_TOOLBAR_VIEW (toolbar), stack);

  adw_dialog_set_title (dialog, _ ("Select Server"));
  adw_dialog_set_content_width (dialog, 400);
  adw_dialog_set_content_height (dialog, 650);
  adw_dialog_set_child (dialog, toolbar);

  gtk_search_entry_set_key_capture_widget (GTK_SEARCH_ENTRY (search), GTK_WIDGET (dialog));
  g_signal_connect_swapped (search, "search-changed",
                            G_CALLBACK (server_dialog_on_search_changed), list);
  g_signal_connect (custom_row, "apply",
                    G_CALLBACK (server_dialog_on_custom_apply), dialog);
  g_signal_connect (custom_row, "changed",
                    G_CALLBACK (server_dialog_on_custom_changed), NULL);
  g_signal_connect_swapped (refresh_button, "clicked",
                            G_CALLBACK (server_dialog_on_refresh_clicked), dialog);
  g_signal_connect (list, "row-activated",
                    G_CALLBACK (server_dialog_on_row_activated), dialog);
  g_object_set_data_full (G_OBJECT (dialog), "bitrate-server-state", state, g_free);

  adw_dialog_present (dialog, GTK_WIDGET (parent));
}

