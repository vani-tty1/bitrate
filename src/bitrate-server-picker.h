#pragma once

#include <adwaita.h>

G_BEGIN_DECLS

typedef void (*BitrateServerPicked) (guint index, gpointer user_data);

void bitrate_show_server_dialog (GtkWindow *parent,
                                  GListModel *names,
                                  guint selected,
                                  BitrateServerPicked picked,
                                  gpointer user_data);

G_END_DECLS
