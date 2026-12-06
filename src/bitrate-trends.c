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

#define TRENDS_MIN_ENTRIES 4

// this is a bootleg copy of bazaars download statistics graph,
// I did try my best to make it close to bazaar by examining how they did it
// in there source code although I think I did a terrible job at drawing the graph
#define PAD 24.0
#define GAP 6.0
#define TICK 7.0
#define PLOT_TOP 28.0

typedef struct
{
  double x, y, w, h;
  double y_max;
  double step;
  int top_tick;
  gint64 t_min, t_max;
  gboolean valid;
} Plot;

struct _BitrateTrends
{
  GtkWidget *container;
  GtkDrawingArea *area;
  GSettings *settings;
  JsonArray *entries;
  BitrateTrendMetric metric;
  GdkRGBA accent;

  Plot plot;
  int selected;
  double pointer_y;
  gboolean focused;

  AdwAnimation *animation;
  double progress;
  gboolean needs_animation;

  GtkEventController *motion;
  GtkEventController *focus;
  GtkEventController *key;
  GtkGesture *drag;
  gboolean drag_claimed;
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

static const Series *
get_series (BitrateTrends *self,
            guint *n_series)
{
  if (self->metric == BITRATE_TREND_PING)
    {
      *n_series = G_N_ELEMENTS (ping_series);
      return ping_series;
    }

  *n_series = G_N_ELEMENTS (speed_series);
  return speed_series;
}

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
node_time (JsonNode *node)
{
  if (!JSON_NODE_HOLDS_OBJECT (node))
    return 0;

  return json_object_get_int_member_with_default (json_node_get_object (node), "timestamp", 0);
}

static gint64
entry_time (JsonArray *entries,
            guint index)
{
  return node_time (json_array_get_element (entries, index));
}

static int
compare_nodes_by_time (gconstpointer a,
                       gconstpointer b)
{
  gint64 ta = node_time ((JsonNode *) a);
  gint64 tb = node_time ((JsonNode *) b);

  return (ta > tb) - (ta < tb);
}

// history order is not guaranteed, the chart needs oldest first
static JsonArray *
sort_entries (JsonArray *entries)
{
  JsonArray *sorted = json_array_new ();
  GList *nodes = json_array_get_elements (entries);

  nodes = g_list_sort (nodes, compare_nodes_by_time);

  for (GList *l = nodes; l != NULL; l = l->next)
    json_array_add_element (sorted, json_node_copy (l->data));

  g_list_free (nodes);
  return sorted;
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

static PangoLayout *
create_small_layout (GtkWidget *widget)
{
  PangoLayout *layout = gtk_widget_create_pango_layout (widget, NULL);
  g_autoptr (PangoAttrList) attrs = pango_attr_list_new ();

  pango_attr_list_insert (attrs, pango_attr_scale_new (0.82));
  pango_attr_list_insert (attrs, pango_attr_font_features_new ("tnum=1"));
  pango_layout_set_attributes (layout, attrs);

  return layout;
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

static double
plot_x (const Plot *p,
        gint64 time)
{
  return p->x + (double) (time - p->t_min) / MAX (p->t_max - p->t_min, 1) * p->w;
}

static double
plot_y (const Plot *p,
        double value)
{
  return p->y + p->h - value / p->y_max * p->h;
}

static gboolean
plot_compute (BitrateTrends *self,
              PangoLayout *layout,
              int width,
              int height)
{
  Plot *p = &self->plot;
  guint n_series;
  const Series *series = get_series (self, &n_series);
  guint n = json_array_get_length (self->entries);
  double max_value = 0.0;
  double est_h;
  int lw, lh, max_ticks, label_w = 0;

  pango_layout_set_text (layout, "0", -1);
  pango_layout_get_pixel_size (layout, &lw, &lh);

  for (guint s = 0; s < n_series; s++)
    {
      for (guint i = 0; i < n; i++)
        max_value = MAX (max_value, entry_value (self->entries, i, series[s].key));
    }

  est_h = height - PLOT_TOP - (TICK + 2.0 + lh + GAP);
  max_ticks = CLAMP ((int) (est_h / (lh * 3.0)), 2, 5);
  p->step = nice_ceiling (max_value / max_ticks);
  p->top_tick = MAX (1, (int) ceil (max_value / p->step - 1e-9));
  p->y_max = p->step * p->top_tick;

  for (int i = 0; i <= p->top_tick; i++)
    {
      g_autofree char *text = g_strdup_printf ("%g", p->step * i);

      pango_layout_set_text (layout, text, -1);
      pango_layout_get_pixel_size (layout, &lw, NULL);
      label_w = MAX (label_w, lw);
    }

  p->x = ceil (PAD + label_w + GAP);
  p->y = PLOT_TOP;
  p->w = floor (width - p->x - PAD);
  p->h = floor (est_h);
  p->t_min = entry_time (self->entries, 0);
  p->t_max = entry_time (self->entries, n - 1);
  p->valid = p->w >= 10 && p->h >= 10;

  return p->valid;
}

// catmull-rom to bezier; control y is clamped so curves never overshoot
static void
add_smooth (cairo_t *cr,
            const double *xs,
            const double *ys,
            guint n)
{
  for (guint i = 0; i + 1 < n; i++)
    {
      guint a = i > 0 ? i - 1 : 0;
      guint d = MIN (i + 2, n - 1);
      double lo = MIN (ys[i], ys[i + 1]);
      double hi = MAX (ys[i], ys[i + 1]);
      double c1y = CLAMP (ys[i] + (ys[i + 1] - ys[a]) / 6.0, lo, hi);
      double c2y = CLAMP (ys[i + 1] - (ys[d] - ys[i]) / 6.0, lo, hi);

      cairo_curve_to (cr,
                      xs[i] + (xs[i + 1] - xs[a]) / 6.0, c1y,
                      xs[i + 1] - (xs[d] - xs[i]) / 6.0, c2y,
                      xs[i + 1], ys[i + 1]);
    }
}

static void
draw_grid (cairo_t *cr,
           PangoLayout *layout,
           const Plot *p,
           const GdkRGBA *fg,
           const GdkRGBA *dim)
{
  double dashes[] = { 3.0, 4.0 };
  double bottom = p->y + p->h;

  cairo_set_line_width (cr, 1.0);

  for (int i = 0; i <= p->top_tick; i++)
    {
      double y = round (bottom - p->h * i / p->top_tick) + 0.5;
      g_autofree char *text = g_strdup_printf ("%g", p->step * i);

      cairo_save (cr);
      if (i == 0)
        cairo_set_source_rgba (cr, fg->red, fg->green, fg->blue, 0.25);
      else
        {
          cairo_set_source_rgba (cr, fg->red, fg->green, fg->blue, 0.12);
          cairo_set_dash (cr, dashes, 2, 0);
        }
      cairo_move_to (cr, p->x, y);
      cairo_line_to (cr, p->x + p->w, y);
      cairo_stroke (cr);
      cairo_restore (cr);

      gdk_cairo_set_source_rgba (cr, dim);
      draw_text (cr, layout, text, p->x - GAP, y, 1.0);
    }
}

static void
draw_time_axis (cairo_t *cr,
                PangoLayout *layout,
                const Plot *p,
                const GdkRGBA *fg,
                const GdkRGBA *dim,
                int width)
{
  gint64 span = p->t_max - p->t_min;
  const char *format = span < 2 * 86400 ? "%R" : "%-d %b";
  int n_ticks = CLAMP ((int) (p->w / 80.0), 2, 6);
  double bottom = p->y + p->h;

  for (int i = 0; i < n_ticks; i++)
    {
      gint64 t = p->t_min + span * i / (n_ticks - 1);
      g_autoptr (GDateTime) dt = g_date_time_new_from_unix_local (t);
      g_autofree char *text = g_date_time_format (dt, format);
      double x = round (plot_x (p, t)) + 0.5;
      int w, h;

      cairo_set_source_rgba (cr, fg->red, fg->green, fg->blue, 0.25);
      cairo_move_to (cr, x, bottom + 1);
      cairo_line_to (cr, x, bottom + 1 + TICK);
      cairo_stroke (cr);

      pango_layout_set_text (layout, text, -1);
      pango_layout_get_pixel_size (layout, &w, &h);
      gdk_cairo_set_source_rgba (cr, dim);
      draw_text (cr, layout, text, CLAMP (x - w / 2.0, 0, MAX (0, width - w)), bottom + TICK + 2 + h / 2.0, 0.0);
    }
}

static void
draw_series (cairo_t *cr,
             const Plot *p,
             const double *xs,
             const double *ys,
             guint n,
             const GdkRGBA *color,
             gboolean fill)
{
  double bottom = p->y + p->h;

  if (fill)
    {
      cairo_pattern_t *grad = cairo_pattern_create_linear (0, p->y, 0, bottom);

      cairo_move_to (cr, xs[0], bottom);
      cairo_line_to (cr, xs[0], ys[0]);
      add_smooth (cr, xs, ys, n);
      cairo_line_to (cr, xs[n - 1], bottom);
      cairo_close_path (cr);

      cairo_pattern_add_color_stop_rgba (grad, 0.0, color->red, color->green, color->blue, 0.35);
      cairo_pattern_add_color_stop_rgba (grad, 1.0, color->red, color->green, color->blue, 0.0);
      cairo_set_source (cr, grad);
      cairo_fill (cr);
      cairo_pattern_destroy (grad);
    }

  cairo_move_to (cr, xs[0], ys[0]);
  add_smooth (cr, xs, ys, n);
  gdk_cairo_set_source_rgba (cr, color);
  cairo_set_line_width (cr, 2.0);
  cairo_set_line_join (cr, CAIRO_LINE_JOIN_ROUND);
  cairo_set_line_cap (cr, CAIRO_LINE_CAP_ROUND);
  cairo_stroke (cr);
}

static void
draw_dot (cairo_t *cr,
          double x,
          double y,
          double radius,
          const GdkRGBA *color,
          double alpha)
{
  cairo_arc (cr, x, y, radius, 0, 2 * G_PI);
  cairo_set_source_rgba (cr, color->red, color->green, color->blue, alpha);
  cairo_fill (cr);
}

static void
rounded_rect (cairo_t *cr,
              double x,
              double y,
              double w,
              double h,
              double r)
{
  cairo_new_sub_path (cr);
  cairo_arc (cr, x + w - r, y + r, r, -G_PI / 2, 0);
  cairo_arc (cr, x + w - r, y + h - r, r, 0, G_PI / 2);
  cairo_arc (cr, x + r, y + h - r, r, G_PI / 2, G_PI);
  cairo_arc (cr, x + r, y + r, r, G_PI, 3 * G_PI / 2);
  cairo_close_path (cr);
}

static char *
build_tooltip_markup (BitrateTrends *self,
                      guint index)
{
  guint n_series;
  const Series *series = get_series (self, &n_series);
  g_autoptr (GDateTime) dt = g_date_time_new_from_unix_local (entry_time (self->entries, index));
  g_autofree char *date = g_date_time_format (dt, "%-d %b, %R");
  g_autofree char *date_esc = g_markup_escape_text (date, -1);
  GString *str = g_string_new (NULL);
  const char *unit = self->metric == BITRATE_TREND_PING ? _ ("ms") : _ ("Mbit/s");

  g_string_append_printf (str, "<b>%s</b>", date_esc);

  for (guint s = 0; s < n_series; s++)
    {
      g_autofree char *label = g_markup_escape_text (_ (series[s].label), -1);
      g_autofree char *unit_esc = g_markup_escape_text (unit, -1);

      g_string_append_printf (str, "\n%s  <tt>%.1f</tt> <small>%s</small>", label,
                              entry_value (self->entries, index, series[s].key), unit_esc);
    }

  return g_string_free (str, FALSE);
}

static void
draw_marker (BitrateTrends *self,
             cairo_t *cr,
             int width,
             int height,
             const GdkRGBA *fg,
             const GdkRGBA *dim)
{
  const Plot *p = &self->plot;
  GtkWidget *widget = GTK_WIDGET (self->area);
  guint n_series;
  const Series *series = get_series (self, &n_series);
  guint n = json_array_get_length (self->entries);
  int k = self->selected >= 0 ? self->selected : (self->focused && self->progress >= 1.0 ? (int) n - 1 : -1);
  double x, primary_y = p->y;
  gboolean dark = adw_style_manager_get_dark (adw_style_manager_get_default ());
  g_autoptr (PangoLayout) layout = gtk_widget_create_pango_layout (widget, NULL);
  g_autofree char *markup = NULL;
  double box_w, box_h, box_x, box_y;
  int tw, th;

  if (k < 0 || k >= (int) n || self->progress < 1.0)
    return;

  x = round (plot_x (p, entry_time (self->entries, k))) + 0.5;

  for (guint s = 0; s < n_series; s++)
    if (series[s].primary)
      primary_y = plot_y (p, entry_value (self->entries, k, series[s].key));

  cairo_set_line_width (cr, 1.0);
  cairo_set_source_rgba (cr, fg->red, fg->green, fg->blue, 0.5);
  cairo_move_to (cr, x, p->y);
  cairo_line_to (cr, x, primary_y);
  cairo_stroke (cr);
  cairo_set_source_rgba (cr, self->accent.red, self->accent.green, self->accent.blue, 0.4);
  cairo_move_to (cr, x, primary_y);
  cairo_line_to (cr, x, p->y + p->h);
  cairo_stroke (cr);

  for (guint s = n_series; s-- > 0;)
    {
      double y = plot_y (p, entry_value (self->entries, k, series[s].key));

      if (series[s].primary)
        {
          draw_dot (cr, x, y, 9.0, &self->accent, 0.25);
          draw_dot (cr, x, y, 5.0, &self->accent, 1.0);
        }
      else
        draw_dot (cr, x, y, 4.0, dim, 1.0);
    }

  markup = build_tooltip_markup (self, k);
  pango_layout_set_markup (layout, markup, -1);
  pango_layout_set_spacing (layout, 3 * PANGO_SCALE);
  pango_layout_get_pixel_size (layout, &tw, &th);

  box_w = tw + 2 * 10.0;
  box_h = th + 2 * 8.0;
  box_x = x + 12.0;
  if (box_x + box_w > width)
    box_x = x - 12.0 - box_w;
  box_y = self->pointer_y >= 0 ? self->pointer_y + 12.0 : primary_y - box_h / 2.0;
  if (self->pointer_y >= 0 && box_y + box_h > height)
    box_y = self->pointer_y - 12.0 - box_h;
  box_x = CLAMP (box_x, 0.0, MAX (0.0, width - box_w));
  box_y = CLAMP (box_y, 0.0, MAX (0.0, height - box_h));

  rounded_rect (cr, box_x + 0.5, box_y + 0.5, box_w - 1, box_h - 1, 8.0);
  if (dark)
    cairo_set_source_rgb (cr, 0.23, 0.23, 0.23);
  else
    cairo_set_source_rgb (cr, 1.0, 1.0, 1.0);
  cairo_fill_preserve (cr);
  cairo_set_source_rgba (cr, fg->red, fg->green, fg->blue, 0.15);
  cairo_stroke (cr);

  gdk_cairo_set_source_rgba (cr, fg);
  cairo_move_to (cr, box_x + 10.0, box_y + 8.0);
  pango_cairo_show_layout (cr, layout);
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
  g_autoptr (PangoLayout) layout = create_small_layout (widget);
  guint n_series;
  const Series *series = get_series (self, &n_series);
  const Plot *p = &self->plot;
  guint n;
  g_autofree double *xs = NULL;
  g_autofree double *ys = NULL;
  GdkRGBA fg, dim;
  double legend_x;
  double reveal;

  if (self->entries == NULL || json_array_get_length (self->entries) < TRENDS_MIN_ENTRIES)
    return;

  if (!plot_compute (self, layout, width, height))
    return;

  // the animation can only run once the widget is mapped, so start it from here
  if (self->needs_animation)
    {
      self->needs_animation = FALSE;
      adw_animation_play (self->animation);
    }

  n = json_array_get_length (self->entries);
  xs = g_new (double, n);
  ys = g_new (double, n);

  gtk_widget_get_color (widget, &fg);
  dim = (GdkRGBA) { fg.red, fg.green, fg.blue, 0.55 };

  draw_grid (cr, layout, p, &fg, &dim);
  draw_time_axis (cr, layout, p, &fg, &dim, width);

  for (guint i = 0; i < n; i++)
    xs[i] = plot_x (p, entry_time (self->entries, i));

  // reveal the lines left to right
  reveal = CLAMP (self->progress, 0.0, 1.0) * p->w;
  cairo_save (cr);
  cairo_rectangle (cr, p->x - PAD, 0, reveal + PAD + (self->progress >= 1.0 ? PAD : 0.0), height);
  cairo_clip (cr);

  for (guint s = n_series; s-- > 0;)
    {
      for (guint i = 0; i < n; i++)
        ys[i] = plot_y (p, entry_value (self->entries, i, series[s].key));

      draw_series (cr, p, xs, ys, n,
                   series[s].primary ? &self->accent : &dim,
                   series[s].primary);
    }

  cairo_restore (cr);

  legend_x = p->x;
  for (guint s = 0; s < n_series; s++)
    {
      int w;

      pango_layout_set_text (layout, _ (series[s].label), -1);
      pango_layout_get_pixel_size (layout, &w, NULL);
      gdk_cairo_set_source_rgba (cr, series[s].primary ? &self->accent : &dim);
      draw_text (cr, layout, _ (series[s].label), legend_x, PLOT_TOP / 2.0, 0.0);
      legend_x += w + 16.0;
    }

  gdk_cairo_set_source_rgba (cr, &dim);
  draw_text (cr, layout, self->metric == BITRATE_TREND_PING ? _ ("ms") : _ ("Mbit/s"),
             p->x + p->w, PLOT_TOP / 2.0, 1.0);

  draw_marker (self, cr, width, height, &fg, &dim);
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
update_description (BitrateTrends *self)
{
  g_autoptr (GDateTime) first = NULL;
  g_autoptr (GDateTime) last = NULL;
  g_autofree char *first_text = NULL;
  g_autofree char *last_text = NULL;
  g_autofree char *text = NULL;
  guint n;

  if (self->entries == NULL || (n = json_array_get_length (self->entries)) < TRENDS_MIN_ENTRIES)
    return;

  first = g_date_time_new_from_unix_local (entry_time (self->entries, 0));
  last = g_date_time_new_from_unix_local (entry_time (self->entries, n - 1));
  first_text = g_date_time_format (first, "%x");
  last_text = g_date_time_format (last, "%x");
  // Translators: accessible description of the trends chart, like "12/01/26 to 12/04/26"
  text = g_strdup_printf (_ ("%s to %s"), first_text, last_text);

  gtk_accessible_update_property (GTK_ACCESSIBLE (self->area),
                                  GTK_ACCESSIBLE_PROPERTY_DESCRIPTION, text,
                                  -1);
}

static void
restart_animation (BitrateTrends *self)
{
  adw_animation_reset (self->animation);
  self->progress = 0.0;
  self->needs_animation = TRUE;
  gtk_widget_queue_draw (GTK_WIDGET (self->area));
}

static void
select_index (BitrateTrends *self,
              int index)
{
  if (index == self->selected)
    return;

  self->selected = index;
  gtk_widget_queue_draw (GTK_WIDGET (self->area));
}

static int
find_index_at (BitrateTrends *self,
               double x)
{
  const Plot *p = &self->plot;
  guint n;
  int best = 0;

  if (!p->valid || self->entries == NULL)
    return -1;

  n = json_array_get_length (self->entries);
  if (n < TRENDS_MIN_ENTRIES ||
      x < p->x - GAP || x > p->x + p->w + GAP)
    return -1;

  for (guint i = 1; i < n; i++)
    {
      double xi = plot_x (p, entry_time (self->entries, i));
      double xb = plot_x (p, entry_time (self->entries, best));

      if (fabs (xi - x) < fabs (xb - x))
        best = i;
    }

  return best;
}

static void
on_motion (GtkEventControllerMotion *controller,
           double x,
           double y,
           BitrateTrends *self)
{
  self->pointer_y = y;
  select_index (self, find_index_at (self, x));
  gtk_widget_queue_draw (GTK_WIDGET (self->area));
}

static void
on_leave (GtkEventControllerMotion *controller,
          BitrateTrends *self)
{
  self->pointer_y = -1.0;
  select_index (self, -1);
}

static void
on_drag_begin (GtkGestureDrag *gesture,
               double x,
               double y,
               BitrateTrends *self)
{
  self->drag_claimed = FALSE;
  self->pointer_y = y;
  select_index (self, find_index_at (self, x));
}

static void
on_drag_update (GtkGestureDrag *gesture,
                double offset_x,
                double offset_y,
                BitrateTrends *self)
{
  double x, y;

  if (!self->drag_claimed)
    {
      if (fabs (offset_x) + fabs (offset_y) < 8.0)
        return;

      // vertical swipe, hand it back to the scrolled window
      if (fabs (offset_y) > fabs (offset_x))
        {
          gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_DENIED);
          select_index (self, -1);
          return;
        }

      self->drag_claimed = TRUE;
      gtk_gesture_set_state (GTK_GESTURE (gesture), GTK_EVENT_SEQUENCE_CLAIMED);
    }

  gtk_gesture_drag_get_start_point (gesture, &x, &y);
  self->pointer_y = y + offset_y;
  select_index (self, find_index_at (self, x + offset_x));
}

static void
on_drag_end (GtkGestureDrag *gesture,
             double offset_x,
             double offset_y,
             BitrateTrends *self)
{
  self->pointer_y = -1.0;
  select_index (self, -1);
}

static gboolean
on_key_pressed (GtkEventControllerKey *controller,
                guint keyval,
                guint keycode,
                GdkModifierType state,
                BitrateTrends *self)
{
  int n = self->entries != NULL ? (int) json_array_get_length (self->entries) : 0;
  int current = self->selected >= 0 ? self->selected : n - 1;
  int target;

  if (n < TRENDS_MIN_ENTRIES)
    return FALSE;

  switch (keyval)
    {
    case GDK_KEY_Left:
      target = current - 1;
      break;
    case GDK_KEY_Right:
      target = current + 1;
      break;
    case GDK_KEY_Home:
      target = 0;
      break;
    case GDK_KEY_End:
      target = n - 1;
      break;
    case GDK_KEY_Escape:
      if (self->selected < 0)
        return FALSE;
      select_index (self, -1);
      return TRUE;
    default:
      return FALSE;
    }

  self->pointer_y = -1.0;
  select_index (self, CLAMP (target, 0, n - 1));
  return TRUE;
}

static void
on_focus_enter (GtkEventControllerFocus *controller,
                BitrateTrends *self)
{
  self->focused = TRUE;
  gtk_widget_queue_draw (GTK_WIDGET (self->area));
}

static void
on_focus_leave (GtkEventControllerFocus *controller,
                BitrateTrends *self)
{
  self->focused = FALSE;
  self->pointer_y = -1.0;
  self->selected = -1;
  gtk_widget_queue_draw (GTK_WIDGET (self->area));
}

static void
on_progress (double value,
             gpointer user_data)
{
  BitrateTrends *self = user_data;

  self->progress = value;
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

static void
setup_controllers (BitrateTrends *self)
{
  GtkWidget *widget = GTK_WIDGET (self->area);

  gtk_widget_set_focusable (widget, TRUE);
  gtk_widget_set_cursor_from_name (widget, "crosshair");

  self->motion = gtk_event_controller_motion_new ();
  g_signal_connect (self->motion, "motion", G_CALLBACK (on_motion), self);
  g_signal_connect (self->motion, "leave", G_CALLBACK (on_leave), self);
  gtk_widget_add_controller (widget, self->motion);

  self->drag = gtk_gesture_drag_new ();
  gtk_gesture_single_set_touch_only (GTK_GESTURE_SINGLE (self->drag), TRUE);
  g_signal_connect (self->drag, "drag-begin", G_CALLBACK (on_drag_begin), self);
  g_signal_connect (self->drag, "drag-update", G_CALLBACK (on_drag_update), self);
  g_signal_connect (self->drag, "drag-end", G_CALLBACK (on_drag_end), self);
  gtk_widget_add_controller (widget, GTK_EVENT_CONTROLLER (self->drag));

  self->key = gtk_event_controller_key_new ();
  g_signal_connect (self->key, "key-pressed", G_CALLBACK (on_key_pressed), self);
  gtk_widget_add_controller (widget, self->key);

  self->focus = gtk_event_controller_focus_new ();
  g_signal_connect (self->focus, "enter", G_CALLBACK (on_focus_enter), self);
  g_signal_connect (self->focus, "leave", G_CALLBACK (on_focus_leave), self);
  gtk_widget_add_controller (widget, self->focus);
}

BitrateTrends *
bitrate_trends_new (GtkWidget *container,
                    GtkDrawingArea *area,
                    GSettings *settings)
{
  BitrateTrends *self = g_new0 (BitrateTrends, 1);

  self->container = container;
  self->area = area;
  g_object_add_weak_pointer (G_OBJECT (area), (gpointer *) &self->area);
  self->settings = g_object_ref (settings);
  self->metric = BITRATE_TREND_SPEED;
  self->selected = -1;
  self->pointer_y = -1.0;

  self->animation = adw_spring_animation_new (GTK_WIDGET (area), 0.0, 1.0,
                                              adw_spring_params_new (1.0, 1.0, 80.0),
                                              adw_callback_animation_target_new (on_progress, self, NULL));
  adw_spring_animation_set_epsilon (ADW_SPRING_ANIMATION (self->animation), 0.0001);

  update_accent (self);
  update_visibility (self);
  setup_controllers (self);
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

  if (self->area != NULL)
    {
      GtkWidget *widget = GTK_WIDGET (self->area);

      g_object_remove_weak_pointer (G_OBJECT (self->area), (gpointer *) &self->area);
      gtk_drawing_area_set_draw_func (GTK_DRAWING_AREA (widget), NULL, NULL, NULL);
      gtk_widget_remove_controller (widget, self->motion);
      gtk_widget_remove_controller (widget, GTK_EVENT_CONTROLLER (self->drag));
      gtk_widget_remove_controller (widget, self->key);
      gtk_widget_remove_controller (widget, self->focus);
    }

  g_clear_object (&self->animation);
  g_clear_pointer (&self->entries, json_array_unref);
  g_clear_object (&self->settings);
  g_free (self);
}

void
bitrate_trends_set_entries (BitrateTrends *self,
                            JsonArray *entries)
{
  JsonArray *old = self->entries;
  gboolean was_shown = old != NULL && json_array_get_length (old) >= TRENDS_MIN_ENTRIES;

  self->entries = entries != NULL ? sort_entries (entries) : NULL;
  g_clear_pointer (&old, json_array_unref);

  self->selected = -1;
  update_visibility (self);
  update_description (self);

  // only animate when the chart first appears
  if (!was_shown && self->entries != NULL &&
      json_array_get_length (self->entries) >= TRENDS_MIN_ENTRIES)
    restart_animation (self);
}

void
bitrate_trends_set_metric (BitrateTrends *self,
                           BitrateTrendMetric metric)
{
  if (self->metric == metric)
    return;

  self->metric = metric;
  self->selected = -1;
  restart_animation (self);
}

