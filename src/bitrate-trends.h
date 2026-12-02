/* bitrate-trends.h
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

#include <gtk/gtk.h>
#include <json-glib/json-glib.h>

G_BEGIN_DECLS

typedef struct _BitrateTrends BitrateTrends;

typedef enum
{
  BITRATE_TREND_SPEED,
  BITRATE_TREND_PING,
} BitrateTrendMetric;

BitrateTrends *bitrate_trends_new (GtkWidget *container,
                                   GtkDrawingArea *area,
                                   GSettings *settings);
void bitrate_trends_free (BitrateTrends *self);
void bitrate_trends_set_entries (BitrateTrends *self,
                                 JsonArray *entries);
void bitrate_trends_set_metric (BitrateTrends *self,
                                BitrateTrendMetric metric);

G_END_DECLS
