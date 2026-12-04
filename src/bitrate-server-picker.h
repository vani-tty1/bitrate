#pragma once

#include <adwaita.h>

G_BEGIN_DECLS

// custom_url is NULL when a server from the list was picked, otherwise index is unused
typedef void (*BitrateServerPicked) (guint index, const char *custom_url, gpointer user_data);

void bitrate_show_server_dialog (GtkWindow *parent,
                                 GListModel *names,
                                 guint selected,
                                 const char *custom_url,
                                 BitrateServerPicked picked,
                                 gpointer user_data);

G_END_DECLS

