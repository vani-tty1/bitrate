#pragma once

#include <adwaita.h>

G_BEGIN_DECLS

// custom_url is NULL when a server from the list was picked, otherwise index is unused
typedef void (*BitrateServerPicked) (guint index, const char *custom_url, gpointer user_data);

// Called once when a refresh ends. names is NULL if the refresh failed, with
// error_log describing why, otherwise it is the new list and selected is the
// row to mark as chosen.
typedef void (*BitrateServersRefreshed) (GListModel *names,
                                         guint selected,
                                         const char *error_log,
                                         gpointer done_data);

typedef void (*BitrateServersRefresh) (BitrateServersRefreshed done,
                                       gpointer done_data,
                                       gpointer user_data);

void bitrate_show_server_dialog (GtkWindow *parent,
                                 GListModel *names,
                                 guint selected,
                                 const char *custom_url,
                                 BitrateServerPicked picked,
                                 BitrateServersRefresh refresh,
                                 gpointer user_data);

G_END_DECLS

