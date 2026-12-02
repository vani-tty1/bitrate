/* bitrate-history.h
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

#include "bitrate-speedtest.h"
#include "bitrate-trends.h"
#include <adwaita.h>

G_BEGIN_DECLS

typedef struct _BitrateHistory BitrateHistory;

BitrateHistory *bitrate_history_new (GtkWindow *window,
                                     GtkListBox *list,
                                     GtkStack *stack,
                                     BitrateTrends *trends);
void bitrate_history_free (BitrateHistory *self);
void bitrate_history_load (BitrateHistory *self);
void bitrate_history_add_result (BitrateHistory *self,
                                 BitrateSpeedtest *test);
void bitrate_history_show_details (BitrateHistory *self,
                                   GtkListBoxRow *row);
void bitrate_history_confirm_clear (BitrateHistory *self);
void bitrate_history_export (BitrateHistory *self);

G_END_DECLS

