/* bitrate-trends.c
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

#include "bitrate-accent.h"
#include "bitrate-trends.h"
#include <adwaita.h>
#include <glib/gi18n.h>
#include <math.h>

// the chart needs at least two results to show a trend.
// you know I am actually losing my mind now
#define TRENDS_MIN_ENTRIES 2

#define PLOT_LEFT 40.0
#define PLOT_RIGHT 8.0
#define PLOT_TOP 28.0
#define PLOT_BOTTOM 22.0
#define GRID_LINES 3

struct _BitrateTrends
{
  GtkWidget *container;
  GtkDrawingArea *area;
  GSettings *settings;
  JsonArray *entries;
  BitrateTrendMetric metric;
  GdkRGBA accent;
};

typedef struct
{
  const char *key;
  const char *label;
  gboolean primary;
} Series;

static const Series speed_series[] = {
  { "download", N_ ("↓ Download"), TRUE },
  { "upload", N_ ("↑ Upload"), FALSE },
};

static const Series ping_series[] = {
  { "ping", N_ ("Ping"), TRUE },
};

static double
entry_value (JsonArray *entries,
             guint index,
             const char *key)
{
  JsonNode *node = json_array_get_element (entries, index);

  if (!JSON_NODE_HOLDS_OBJECT (node))
    return 0.0;

  return json_object_get_double_member_with_default (json_node_get_object (node), key, 0.0);
}

static gint64
entry_time (JsonArray *entries,
            guint index)
{
  JsonNode *node = json_array_get_element (entries, index);

  if (!JSON_NODE_HOLDS_OBJECT (node))
    return 0;

  return json_object_get_int_member_with_default (json_node_get_object (node), "timestamp", 0);
}

static double
nice_ceiling (double value)
{
  double magnitude;
  double fraction;

  if (value <= 0.0)
    return 1.0;

  magnitude = pow (10.0, floor (log10 (value)));
  fraction = value / magnitude;

  if (fraction <= 1.0)
    return magnitude;
  if (fraction <= 2.0)
    return 2.0 * magnitude;
  if (fraction <= 5.0)
    return 5.0 * magnitude;

  return 10.0 * magnitude;
}

static void
draw_text (cairo_t *cr,
           PangoLayout *layout,
           const char *text,
           double x,
           double y,
           double align)
{
  int w, h;

  pango_layout_set_text (layout, text, -1);
  pango_layout_get_pixel_size (layout, &w, &h);
  cairo_move_to (cr, x - w * align, y - h / 2.0);
  pango_cairo_show_layout (cr, layout);
}

static void
draw_series (cairo_t *cr,
             JsonArray *entries,
             const Series *series,
             const GdkRGBA *color,
             double max,
             gint64 t_min,
             gint64 t_max,
             double plot_w,
             double plot_h)
{
  guint n = json_array_get_length (entries);
  double span = MAX (t_max - t_min, 1);

  cairo_save (cr);
  cairo_translate (cr, PLOT_LEFT, PLOT_TOP);

  for (guint i = 0; i < n; i++)
    {
      double x = (entry_time (entries, i) - t_min) / span * plot_w;
      double y = plot_h - entry_value (entries, i, series->key) / max * plot_h;

      if (i == 0)
        cairo_move_to (cr, x, y);
      else
        cairo_line_to (cr, x, y);
    }

  gdk_cairo_set_source_rgba (cr, color);
  cairo_set_line_width (cr, 2.0);
  cairo_set_line_join (cr, CAIRO_LINE_JOIN_ROUND);
  cairo_set_line_cap (cr, CAIRO_LINE_CAP_ROUND);

  if (series->primary)
    {
      cairo_path_t *line = cairo_copy_path (cr);
      double last_x = (entry_time (entries, n - 1) - t_min) / span * plot_w;

      cairo_line_to (cr, last_x, plot_h);
      cairo_line_to (cr, 0, plot_h);
      cairo_close_path (cr);
      cairo_set_source_rgba (cr, color->red, color->green, color->blue, 0.15);
      cairo_fill (cr);

      cairo_new_path (cr);
      cairo_append_path (cr, line);
      cairo_path_destroy (line);
      gdk_cairo_set_source_rgba (cr, color);
    }

  cairo_stroke (cr);

  if (n <= 20)
    {
      for (guint i = 0; i < n; i++)
        {
          double x = (entry_time (entries, i) - t_min) / span * plot_w;
          double y = plot_h - entry_value (entries, i, series->key) / max * plot_h;

          cairo_arc (cr, x, y, 3.0, 0, 2 * G_PI);
          cairo_fill (cr);
        }
    }

  cairo_restore (cr);
}

static void
trends_draw (GtkDrawingArea *area,
             cairo_t *cr,
             int width,
             int height,
             gpointer user_data)
{
  BitrateTrends *self = user_data;
  GtkWidget *widget = GTK_WIDGET (area);
  g_autoptr (PangoLayout) layout = gtk_widget_create_pango_layout (widget, NULL);
  g_autoptr (PangoAttrList) attrs = pango_attr_list_new ();
  const Series *series = self->metric == BITRATE_TREND_PING ? ping_series : speed_series;
  guint n_series = self->metric == BITRATE_TREND_PING ? G_N_ELEMENTS (ping_series) : G_N_ELEMENTS (speed_series);
  double plot_w = width - PLOT_LEFT - PLOT_RIGHT;
  double plot_h = height - PLOT_TOP - PLOT_BOTTOM;
  guint n;
  double max = 0.0;
  gint64 t_min, t_max;
  GdkRGBA fg, dim;
  double legend_x = PLOT_LEFT;

  if (self->entries == NULL || json_array_get_length (self->entries) < TRENDS_MIN_ENTRIES)
    return;

  n = json_array_get_length (self->entries);
  t_min = entry_time (self->entries, 0);
  t_max = entry_time (self->entries, n - 1);

  for (guint s = 0; s < n_series; s++)
    {
      for (guint i = 0; i < n; i++)
        max = MAX (max, entry_value (self->entries, i, series[s].key));
    }
  max = nice_ceiling (max);

  gtk_widget_get_color (widget, &fg);
  dim = (GdkRGBA) { fg.red, fg.green, fg.blue, 0.55 };

  pango_attr_list_insert (attrs, pango_attr_scale_new (PANGO_SCALE_SMALL));
  pango_layout_set_attributes (layout, attrs);

  cairo_set_line_width (cr, 1.0);
  for (int i = 0; i < GRID_LINES; i++)
    {
      double y = PLOT_TOP + plot_h - plot_h * i / (GRID_LINES - 1);
      g_autofree char *text = g_strdup_printf ("%g", max * i / (GRID_LINES - 1));

      cairo_set_source_rgba (cr, fg.red, fg.green, fg.blue, 0.12);
      cairo_move_to (cr, PLOT_LEFT, y + 0.5);
      cairo_line_to (cr, width - PLOT_RIGHT, y + 0.5);
      cairo_stroke (cr);

      gdk_cairo_set_source_rgba (cr, &dim);
      draw_text (cr, layout, text, PLOT_LEFT - 8.0, y, 1.0);
    }

  for (guint s = n_series; s-- > 0;)
    draw_series (cr, self->entries, &series[s],
                 series[s].primary ? &self->accent : &dim,
                 max, t_min, t_max, plot_w, plot_h);

  for (guint s = 0; s < n_series; s++)
    {
      int w, h;

      pango_layout_set_text (layout, _ (series[s].label), -1);
      pango_layout_get_pixel_size (layout, &w, &h);
      gdk_cairo_set_source_rgba (cr, series[s].primary ? &self->accent : &dim);
      draw_text (cr, layout, _ (series[s].label), legend_x, PLOT_TOP / 2.0, 0.0);
      legend_x += w + 16.0;
    }

  gdk_cairo_set_source_rgba (cr, &dim);
  draw_text (cr, layout, self->metric == BITRATE_TREND_PING ? _ ("ms") : _ ("Mbit/s"),
             width - PLOT_RIGHT, PLOT_TOP / 2.0, 1.0);

  {
    g_autoptr (GDateTime) first = g_date_time_new_from_unix_local (t_min);
    g_autoptr (GDateTime) last = g_date_time_new_from_unix_local (t_max);
    g_autofree char *first_text = g_date_time_format (first, "%x");
    g_autofree char *last_text = g_date_time_format (last, "%x");
    double y = height - PLOT_BOTTOM / 2.0;

    draw_text (cr, layout, first_text, PLOT_LEFT, y, 0.0);
    draw_text (cr, layout, last_text, width - PLOT_RIGHT, y, 1.0);
  }
}

static void
update_visibility (BitrateTrends *self)
{
  gtk_widget_set_visible (self->container,
                          self->entries != NULL &&
                              json_array_get_length (self->entries) >= TRENDS_MIN_ENTRIES);
  gtk_widget_queue_draw (GTK_WIDGET (self->area));
}

static void
update_accent (BitrateTrends *self)
{
  bitrate_accent_get_current (self->settings, &self->accent);
  gtk_widget_queue_draw (GTK_WIDGET (self->area));
}

static void
on_accent_changed (gpointer instance,
                   gpointer pspec_or_key,
                   BitrateTrends *self)
{
  update_accent (self);
}

BitrateTrends *
bitrate_trends_new (GtkWidget *container,
                    GtkDrawingArea *area,
                    GSettings *settings)
{
  BitrateTrends *self = g_new0 (BitrateTrends, 1);

  self->container = container;
  self->area = area;
  self->settings = g_object_ref (settings);
  self->metric = BITRATE_TREND_SPEED;

  update_accent (self);
  update_visibility (self);
  gtk_drawing_area_set_draw_func (area, trends_draw, self, NULL);

  g_signal_connect (settings, "changed::accent-color",
                    G_CALLBACK (on_accent_changed), self);
  g_signal_connect (adw_style_manager_get_default (), "notify::accent-color-rgba",
                    G_CALLBACK (on_accent_changed), self);

  return self;
}

void
bitrate_trends_free (BitrateTrends *self)
{
  if (self == NULL)
    return;

  g_signal_handlers_disconnect_by_data (self->settings, self);
  g_signal_handlers_disconnect_by_data (adw_style_manager_get_default (), self);
  gtk_drawing_area_set_draw_func (self->area, NULL, NULL, NULL);

  g_clear_pointer (&self->entries, json_array_unref);
  g_clear_object (&self->settings);
  g_free (self);
}

void
bitrate_trends_set_entries (BitrateTrends *self,
                            JsonArray *entries)
{
  JsonArray *old = self->entries;

  self->entries = entries != NULL ? json_array_ref (entries) : NULL;
  g_clear_pointer (&old, json_array_unref);

  update_visibility (self);
}

void
bitrate_trends_set_metric (BitrateTrends *self,
                           BitrateTrendMetric metric)
{
  self->metric = metric;
  gtk_widget_queue_draw (GTK_WIDGET (self->area));
}
