#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <gtk/gtk.h>
#include <libxfce4panel/libxfce4panel.h>
#include <libxfce4util/libxfce4util.h>

#include <string.h>

#define BRIGHTNESS_MIN 1
#define BRIGHTNESS_MAX 300

typedef struct
{
  gchar   *name;
  gboolean primary;
}
MonitorInfo;

typedef struct
{
  gchar     *name;
  gint       brightness;
  GtkWidget *label;
}
MonitorRow;

typedef struct
{
  gint delta;
  MonitorRow *row;
}
StepButton;

typedef struct
{
  XfcePanelPlugin *plugin;
  GtkWidget       *button;
  GtkWidget       *popup;
  GtkWidget       *content;
  GtkSizeGroup    *groups[6];
  GPtrArray       *rows;
  GHashTable      *persisted;
  gboolean         grabbed;
  gboolean         syncing;
}
PluginData;

static void apply_brightness (MonitorRow *row, gint value);

static void
monitor_info_free (gpointer data)
{
  MonitorInfo *mon = data;

  g_free (mon->name);
  g_free (mon);
}

static void
monitor_row_free (gpointer data)
{
  MonitorRow *row = data;

  g_free (row->name);
  g_free (row);
}

static GPtrArray *
detect_monitors (void)
{
  GPtrArray *monitors = g_ptr_array_new_with_free_func (monitor_info_free);
  gchar *output = NULL;
  gchar **lines;
  GError *error = NULL;
  guint i;

  if (g_spawn_command_line_sync ("xrandr --listmonitors", &output, NULL, NULL, &error))
    {
      lines = g_strsplit (output, "\n", -1);

      for (i = 0; lines[i] != NULL; i++)
        {
          gchar *line = g_strstrip (lines[i]);
          gchar **tokens;
          guint j;

          if (*line == '\0' || g_str_has_prefix (line, "Monitors:"))
            continue;

          tokens = g_strsplit_set (line, " \t", -1);

          for (j = 0; tokens[j] != NULL; j++)
            {
              const gchar *token = tokens[j];

              if (*token != '+')
                continue;

              {
                const gchar *p = token + 1;
                MonitorInfo *mon = g_new0 (MonitorInfo, 1);

                if (*p == '*')
                  {
                    mon->primary = TRUE;
                    p++;
                  }

                mon->name = g_strdup (p);
                g_ptr_array_add (monitors, mon);
              }

              break;
            }

          g_strfreev (tokens);
        }

      g_strfreev (lines);
      g_free (output);
    }
  else
    {
      g_clear_error (&error);
    }

  if (monitors->len == 0)
    {
      if (g_spawn_command_line_sync ("xrandr --query", &output, NULL, NULL, NULL))
        {
          lines = g_strsplit (output, "\n", -1);

          for (i = 0; lines[i] != NULL; i++)
            {
              gchar *line = g_strstrip (lines[i]);
              gchar **tokens;

              if (!g_str_has_suffix (line, " connected") &&
                  strstr (line, " connected ") == NULL)
                continue;

              tokens = g_strsplit_set (line, " \t", -1);

              if (tokens[0] != NULL && *tokens[0] != '\0')
                {
                  MonitorInfo *mon = g_new0 (MonitorInfo, 1);

                  mon->name = g_strdup (tokens[0]);
                  mon->primary = (strstr (line, " primary ") != NULL ||
                                  g_str_has_prefix (line + strlen (tokens[0]), " primary"));

                  g_ptr_array_add (monitors, mon);
                }

              g_strfreev (tokens);
            }

          g_strfreev (lines);
          g_free (output);
        }
    }

  if (monitors->len > 1)
    {
      GPtrArray *sorted = g_ptr_array_new_with_free_func (monitor_info_free);

      for (i = 0; i < monitors->len; i++)
        {
          MonitorInfo *mon = g_ptr_array_index (monitors, i);

          if (mon->primary)
            {
              MonitorInfo *copy = g_new0 (MonitorInfo, 1);

              copy->name = g_strdup (mon->name);
              copy->primary = TRUE;
              g_ptr_array_add (sorted, copy);
            }
        }

      for (i = 0; i < monitors->len; i++)
        {
          MonitorInfo *mon = g_ptr_array_index (monitors, i);

          if (!mon->primary)
            {
              MonitorInfo *copy = g_new0 (MonitorInfo, 1);

              copy->name = g_strdup (mon->name);
              copy->primary = FALSE;
              g_ptr_array_add (sorted, copy);
            }
        }

      g_ptr_array_free (monitors, TRUE);
      monitors = sorted;
    }

  return monitors;
}

static void
apply_brightness (MonitorRow *row,
                  gint        value)
{
  gchar *brightness;
  gchar *path;
  const gchar *argv[6];

  value = CLAMP (value, BRIGHTNESS_MIN, BRIGHTNESS_MAX);

  brightness = g_strdup_printf ("%.2f", value / 100.0);
  path = g_find_program_in_path ("xrandr");

  if (path != NULL)
    {
      argv[0] = "xrandr";
      argv[1] = "--output";
      argv[2] = row->name;
      argv[3] = "--brightness";
      argv[4] = brightness;
      argv[5] = NULL;

      g_spawn_async (NULL, (gchar **) argv, NULL,
                     G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL |
                     G_SPAWN_STDERR_TO_DEV_NULL,
                     NULL, NULL, NULL, NULL);
    }

  g_free (path);
  g_free (brightness);
}

static void
set_brightness (MonitorRow *row,
                gint        value)
{
  gchar *text;

  value = CLAMP (value, BRIGHTNESS_MIN, BRIGHTNESS_MAX);

  if (value == row->brightness)
    return;

  row->brightness = value;
  apply_brightness (row, value);

  text = g_strdup_printf ("%d%%", value);
  gtk_label_set_text (GTK_LABEL (row->label), text);
  g_free (text);
}

static void
on_step_clicked (GtkButton *button,
                 gpointer   user_data)
{
  StepButton *step = user_data;

  (void) button;

  set_brightness (step->row, step->row->brightness + step->delta);
}

static void
step_button_free (gpointer data,
                  GClosure *closure)
{
  (void) closure;

  g_free (data);
}

static GtkWidget *
make_step_button (PluginData *pd,
                  MonitorRow *row,
                  gint        delta,
                  const gchar *icon_name,
                  const gchar *tooltip)
{
  GtkWidget *button;
  GtkWidget *image;
  StepButton *step;

  button = gtk_button_new ();
  gtk_button_set_relief (GTK_BUTTON (button), GTK_RELIEF_NONE);
  gtk_widget_set_focus_on_click (button, FALSE);

  image = gtk_image_new_from_resource (icon_name);
  gtk_image_set_pixel_size (GTK_IMAGE (image), 18);
  gtk_button_set_image (GTK_BUTTON (button), image);

  gtk_widget_set_tooltip_text (button, tooltip);

  step = g_new0 (StepButton, 1);
  step->delta = delta;
  step->row = row;

  g_object_set_data (G_OBJECT (button), "brightness-plugin-data", pd);
  g_signal_connect_data (button, "clicked", G_CALLBACK (on_step_clicked),
                         step, step_button_free, 0);

  return button;
}

static void
clear_rows (PluginData *pd)
{
  GList *children, *l;

  children = gtk_container_get_children (GTK_CONTAINER (pd->content));

  for (l = children; l != NULL; l = l->next)
    gtk_widget_destroy (GTK_WIDGET (l->data));

  g_list_free (children);

  if (pd->rows != NULL)
    g_ptr_array_free (pd->rows, TRUE);

  pd->rows = NULL;
}

static void
build_rows (PluginData *pd,
            GHashTable *brightness)
{
  GPtrArray *monitors;
  guint i;

  clear_rows (pd);

  pd->rows = g_ptr_array_new_with_free_func (monitor_row_free);
  monitors = detect_monitors ();

  for (i = 0; i < monitors->len; i++)
    {
      MonitorInfo *mon = g_ptr_array_index (monitors, i);
      MonitorRow *row = g_new0 (MonitorRow, 1);
      GtkWidget *hbox;
      GtkWidget *button;
      gpointer stored;
      gchar *text;

      row->name = g_strdup (mon->name);
      stored = g_hash_table_lookup (brightness, row->name);
      row->brightness = stored != NULL ? GPOINTER_TO_INT (stored) : 100;
      row->brightness = CLAMP (row->brightness, BRIGHTNESS_MIN, BRIGHTNESS_MAX);

      hbox = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 2);

      {
        GtkWidget *name_label = gtk_label_new (row->name);

        gtk_label_set_xalign (GTK_LABEL (name_label), 0.0);
        gtk_widget_set_margin_end (name_label, 6);
        gtk_box_pack_start (GTK_BOX (hbox), name_label, FALSE, FALSE, 0);
        gtk_size_group_add_widget (pd->groups[0], name_label);
      }

      button = make_step_button (pd, row, -5, "/org/xfce/brightness/icons/minus-5.png",
                                 "Decrease brightness by 5%");
      gtk_box_pack_start (GTK_BOX (hbox), button, FALSE, FALSE, 0);
      gtk_size_group_add_widget (pd->groups[1], button);

      button = make_step_button (pd, row, -1, "/org/xfce/brightness/icons/minus-1.png",
                                 "Decrease brightness by 1%");
      gtk_box_pack_start (GTK_BOX (hbox), button, FALSE, FALSE, 0);
      gtk_size_group_add_widget (pd->groups[2], button);

      row->label = gtk_label_new (NULL);
      text = g_strdup_printf ("%d%%", row->brightness);
      gtk_label_set_text (GTK_LABEL (row->label), text);
      g_free (text);
      gtk_label_set_xalign (GTK_LABEL (row->label), 0.5);
      gtk_label_set_width_chars (GTK_LABEL (row->label), 4);
      gtk_box_pack_start (GTK_BOX (hbox), row->label, TRUE, TRUE, 0);
      gtk_size_group_add_widget (pd->groups[3], row->label);

      button = make_step_button (pd, row, 1, "/org/xfce/brightness/icons/plus-1.png",
                                 "Increase brightness by 1%");
      gtk_box_pack_start (GTK_BOX (hbox), button, FALSE, FALSE, 0);
      gtk_size_group_add_widget (pd->groups[4], button);

      button = make_step_button (pd, row, 5, "/org/xfce/brightness/icons/plus-5.png",
                                 "Increase brightness by 5%");
      gtk_box_pack_start (GTK_BOX (hbox), button, FALSE, FALSE, 0);
      gtk_size_group_add_widget (pd->groups[5], button);

      gtk_box_pack_start (GTK_BOX (pd->content), hbox, FALSE, FALSE, 0);

      g_ptr_array_add (pd->rows, row);
    }

  g_ptr_array_free (monitors, TRUE);
}

static GHashTable *
collect_brightness (PluginData *pd)
{
  GHashTable *table;
  guint i;

  table = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

  if (pd->rows != NULL)
    {
      for (i = 0; i < pd->rows->len; i++)
        {
          MonitorRow *row = g_ptr_array_index (pd->rows, i);

          g_hash_table_insert (table, g_strdup (row->name),
                               GINT_TO_POINTER (row->brightness));
        }
    }

  return table;
}

static void
load_persisted (PluginData *pd)
{
  gchar *file;
  XfceRc *rc;
  gchar **groups;
  guint i;

  file = xfce_panel_plugin_lookup_rc_file (pd->plugin);

  if (file == NULL)
    return;

  rc = xfce_rc_simple_open (file, TRUE);
  g_free (file);

  if (rc == NULL)
    return;

  groups = xfce_rc_get_groups (rc);

  if (groups != NULL)
    {
      for (i = 0; groups[i] != NULL; i++)
        {
          if (xfce_rc_has_group (rc, groups[i]))
            {
              xfce_rc_set_group (rc, groups[i]);
              g_hash_table_insert (pd->persisted, g_strdup (groups[i]),
                                   GINT_TO_POINTER (xfce_rc_read_int_entry (rc, "brightness", 100)));
            }
        }

      g_strfreev (groups);
    }

  xfce_rc_close (rc);
}

static void
save_persisted (PluginData *pd)
{
  gchar *file;
  XfceRc *rc;
  guint i;

  file = xfce_panel_plugin_save_location (pd->plugin, TRUE);

  if (file == NULL)
    return;

  rc = xfce_rc_simple_open (file, FALSE);
  g_free (file);

  if (rc == NULL)
    return;

  if (pd->rows != NULL)
    {
      for (i = 0; i < pd->rows->len; i++)
        {
          MonitorRow *row = g_ptr_array_index (pd->rows, i);

          xfce_rc_set_group (rc, row->name);
          xfce_rc_write_int_entry (rc, "brightness", row->brightness);
        }
    }

  xfce_rc_close (rc);
}

static void
hide_popup (PluginData *pd)
{
  if (!gtk_widget_get_visible (pd->popup))
    return;

  gtk_widget_hide (pd->popup);

  if (pd->grabbed)
    {
      gtk_grab_remove (pd->popup);
      pd->grabbed = FALSE;
    }

  if (gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (pd->button)))
    {
      pd->syncing = TRUE;
      gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (pd->button), FALSE);
      pd->syncing = FALSE;
    }
}

static void
position_popup (PluginData *pd)
{
  GdkWindow *window;
  GtkAllocation alloc;
  GtkRequisition req;
  GdkDisplay *display;
  GdkMonitor *monitor;
  GdkRectangle geometry;
  XfceScreenPosition position;
  gint origin_x, origin_y;
  gint button_x, button_y, button_w, button_h;
  gint x, y;

  if (!gtk_widget_get_realized (pd->button))
    return;

  window = gtk_widget_get_window (pd->button);

  if (window == NULL)
    return;

  gdk_window_get_origin (window, &origin_x, &origin_y);
  gtk_widget_get_allocation (pd->button, &alloc);

  button_x = origin_x + alloc.x;
  button_y = origin_y + alloc.y;
  button_w = alloc.width;
  button_h = alloc.height;

  gtk_widget_get_preferred_size (pd->popup, NULL, &req);

  display = gtk_widget_get_display (pd->button);
  monitor = gdk_display_get_monitor_at_point (display, button_x, button_y);

  if (monitor == NULL)
    monitor = gdk_display_get_monitor (display, 0);

  if (monitor != NULL)
    gdk_monitor_get_geometry (monitor, &geometry);
  else
    {
      geometry.x = 0;
      geometry.y = 0;
      geometry.width = 0;
      geometry.height = 0;
    }

  position = xfce_panel_plugin_get_screen_position (pd->plugin);

  if (xfce_screen_position_is_horizontal (position))
    {
      x = button_x;

      if (xfce_screen_position_is_bottom (position))
        y = button_y - req.height;
      else
        y = button_y + button_h;
    }
  else
    {
      y = button_y;

      if (xfce_screen_position_is_right (position))
        x = button_x - req.width;
      else
        x = button_x + button_w;
    }

  x = CLAMP (x, geometry.x, MAX (geometry.x, geometry.x + geometry.width - req.width));
  y = CLAMP (y, geometry.y, MAX (geometry.y, geometry.y + geometry.height - req.height));

  gtk_window_move (GTK_WINDOW (pd->popup), x, y);
}

static void
show_popup (PluginData *pd)
{
  GHashTable *brightness;

  brightness = collect_brightness (pd);
  build_rows (pd, brightness);
  g_hash_table_destroy (brightness);

  gtk_widget_show_all (pd->popup);
  position_popup (pd);

  gtk_grab_add (pd->popup);
  pd->grabbed = TRUE;
  gtk_widget_grab_focus (pd->popup);

  if (!gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (pd->button)))
    {
      pd->syncing = TRUE;
      gtk_toggle_button_set_active (GTK_TOGGLE_BUTTON (pd->button), TRUE);
      pd->syncing = FALSE;
    }
}

static void
on_toggled (GtkToggleButton *button,
            gpointer         user_data)
{
  PluginData *pd = user_data;

  if (pd->syncing)
    return;

  if (gtk_toggle_button_get_active (button))
    show_popup (pd);
  else
    hide_popup (pd);
}

static gboolean
window_is_inside (GdkWindow *window,
                  GdkWindow *ancestor)
{
  while (window != NULL)
    {
      if (window == ancestor)
        return TRUE;

      window = gdk_window_get_parent (window);
    }

  return FALSE;
}

static gboolean
on_popup_button_press (GtkWidget      *widget,
                       GdkEventButton *event,
                       gpointer        user_data)
{
  PluginData *pd = user_data;
  GdkWindow *popup_window;

  popup_window = gtk_widget_get_window (widget);

  if (popup_window == NULL ||
      !window_is_inside (event->window, popup_window))
    {
      hide_popup (pd);
      return TRUE;
    }

  return FALSE;
}

static gboolean
on_popup_key_press (GtkWidget    *widget,
                    GdkEventKey  *event,
                    gpointer      user_data)
{
  PluginData *pd = user_data;

  (void) widget;

  if (event->keyval == GDK_KEY_Escape)
    {
      hide_popup (pd);
      return TRUE;
    }

  return FALSE;
}

static gboolean
on_size_changed (XfcePanelPlugin *plugin,
                 gint             size,
                 gpointer         user_data)
{
  PluginData *pd = user_data;
  gint icon_size;
  GtkWidget *image;

  (void) size;

  icon_size = xfce_panel_plugin_get_icon_size (plugin);
  image = gtk_button_get_image (GTK_BUTTON (pd->button));

  if (image != NULL)
    gtk_image_set_pixel_size (GTK_IMAGE (image), icon_size);

  return TRUE;
}

static void
plugin_data_free (gpointer data)
{
  PluginData *pd = data;
  guint i;

  if (pd->popup != NULL)
    gtk_widget_destroy (pd->popup);

  if (pd->rows != NULL)
    g_ptr_array_free (pd->rows, TRUE);

  if (pd->persisted != NULL)
    g_hash_table_destroy (pd->persisted);

  for (i = 0; i < G_N_ELEMENTS (pd->groups); i++)
    {
      if (pd->groups[i] != NULL)
        g_object_unref (pd->groups[i]);
    }

  g_free (pd);
}

static void
on_plugin_destroy (XfcePanelPlugin *plugin,
                   gpointer         user_data)
{
  PluginData *pd = user_data;

  (void) plugin;

  hide_popup (pd);
  g_object_set_data (G_OBJECT (pd->plugin), "brightness-plugin-data", NULL);
}

static void
on_plugin_save (XfcePanelPlugin *plugin,
                gpointer         user_data)
{
  PluginData *pd = user_data;

  (void) plugin;

  save_persisted (pd);
}

static void
brightness_construct (XfcePanelPlugin *plugin)
{
  PluginData *pd;
  GtkWidget *image;
  GtkWidget *frame;
  guint i;

  xfce_panel_plugin_set_small (plugin, TRUE);
  xfce_panel_plugin_set_expand (plugin, FALSE);

  pd = g_new0 (PluginData, 1);
  pd->plugin = plugin;
  pd->persisted = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

  for (i = 0; i < G_N_ELEMENTS (pd->groups); i++)
    {
      pd->groups[i] = gtk_size_group_new (GTK_SIZE_GROUP_BOTH);
    }

  pd->button = gtk_toggle_button_new ();
  gtk_button_set_relief (GTK_BUTTON (pd->button), GTK_RELIEF_NONE);
  gtk_widget_set_focus_on_click (pd->button, FALSE);
  gtk_widget_set_tooltip_text (pd->button, "Monitor brightness");

  image = gtk_image_new_from_icon_name ("display-brightness-symbolic",
                                        GTK_ICON_SIZE_BUTTON);
  gtk_button_set_image (GTK_BUTTON (pd->button), image);
  gtk_widget_show_all (pd->button);

  gtk_container_add (GTK_CONTAINER (plugin), pd->button);
  xfce_panel_plugin_add_action_widget (plugin, pd->button);

  pd->popup = gtk_window_new (GTK_WINDOW_POPUP);
  gtk_window_set_type_hint (GTK_WINDOW (pd->popup), GDK_WINDOW_TYPE_HINT_POPUP_MENU);
  gtk_window_set_decorated (GTK_WINDOW (pd->popup), FALSE);
  gtk_window_set_resizable (GTK_WINDOW (pd->popup), FALSE);
  gtk_window_set_skip_taskbar_hint (GTK_WINDOW (pd->popup), TRUE);
  gtk_window_set_skip_pager_hint (GTK_WINDOW (pd->popup), TRUE);
  gtk_window_set_keep_above (GTK_WINDOW (pd->popup), TRUE);
  gtk_window_set_accept_focus (GTK_WINDOW (pd->popup), TRUE);

  frame = gtk_frame_new (NULL);
  gtk_frame_set_shadow_type (GTK_FRAME (frame), GTK_SHADOW_OUT);
  gtk_container_add (GTK_CONTAINER (pd->popup), frame);

  pd->content = gtk_box_new (GTK_ORIENTATION_VERTICAL, 4);
  gtk_container_set_border_width (GTK_CONTAINER (pd->content), 6);
  gtk_container_add (GTK_CONTAINER (frame), pd->content);

  load_persisted (pd);
  build_rows (pd, pd->persisted);

  for (i = 0; i < pd->rows->len; i++)
    {
      MonitorRow *row = g_ptr_array_index (pd->rows, i);

      apply_brightness (row, row->brightness);
    }

  g_object_set_data_full (G_OBJECT (plugin), "brightness-plugin-data", pd,
                          plugin_data_free);

  g_signal_connect (pd->button, "toggled", G_CALLBACK (on_toggled), pd);
  g_signal_connect (pd->popup, "button-press-event",
                    G_CALLBACK (on_popup_button_press), pd);
  g_signal_connect (pd->popup, "key-press-event",
                    G_CALLBACK (on_popup_key_press), pd);
  g_signal_connect (plugin, "size-changed", G_CALLBACK (on_size_changed), pd);
  g_signal_connect (plugin, "save", G_CALLBACK (on_plugin_save), pd);
  g_signal_connect (plugin, "destroy", G_CALLBACK (on_plugin_destroy), pd);

  gtk_widget_show (GTK_WIDGET (plugin));
}

XFCE_PANEL_PLUGIN_REGISTER (brightness_construct);
