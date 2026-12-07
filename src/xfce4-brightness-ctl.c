#include <glib.h>
#include <glib/gstdio.h>

#include <X11/Xlib.h>
#include <X11/extensions/Xrandr.h>

#include <string.h>

#define BRIGHTNESS_PERCENT_MAX 1000
#define MIN_BRIGHTNESS_DEFAULT 10.0
#define MAX_BRIGHTNESS_DEFAULT 300.0
#define CONFIG_VALUE_MAX 1000.0
#define CONFIG_VALUE_MIN 5.0

typedef struct
{
  gchar *name;
}
Monitor;

static void
monitor_free (gpointer data)
{
  Monitor *monitor = data;

  g_free (monitor->name);
  g_free (monitor);
}

static gchar *
config_dir (void)
{
  gchar *dir;

  dir = g_build_filename (g_get_user_config_dir (), "xfce4",
                          "brightness-applet", NULL);
  g_mkdir_with_parents (dir, 0700);

  return dir;
}

static gchar *
state_file_path (void)
{
  gchar *dir;
  gchar *path;

  dir = config_dir ();
  path = g_build_filename (dir, "state.rc", NULL);
  g_free (dir);

  return path;
}

static gchar *
config_file_path (void)
{
  gchar *dir;
  gchar *path;

  dir = config_dir ();
  path = g_build_filename (dir, "config.toml", NULL);
  g_free (dir);

  return path;
}

static gint
config_min_to_percent (gdouble value)
{
  gint rounded = (gint) value;

  if ((gdouble) rounded < value)
    rounded++;

  return CLAMP (rounded, 1, BRIGHTNESS_PERCENT_MAX);
}

static gint
config_max_to_percent (gdouble value)
{
  return CLAMP ((gint) value, 1, BRIGHTNESS_PERCENT_MAX);
}

static void
load_config (gint *min_percent,
             gint *max_percent)
{
  gchar *path;
  gchar *contents = NULL;
  gdouble min_value = MIN_BRIGHTNESS_DEFAULT;
  gdouble max_value = MAX_BRIGHTNESS_DEFAULT;
  gboolean min_invalid = FALSE;
  gboolean max_invalid = FALSE;
  gdouble invalid_min = 0.0;
  gdouble invalid_max = 0.0;

  path = config_file_path ();

  if (g_file_get_contents (path, &contents, NULL, NULL))
    {
      gchar **lines = g_strsplit (contents, "\n", -1);
      guint i;

      for (i = 0; lines[i] != NULL; i++)
        {
          gchar *line = g_strstrip (lines[i]);
          gchar *comment;
          gchar *equals;
          gchar *key;
          gchar *value_string;
          gdouble parsed;

          if (*line == '\0' || *line == '#')
            continue;

          comment = strchr (line, '#');

          if (comment != NULL)
            *comment = '\0';

          equals = strchr (line, '=');

          if (equals == NULL)
            continue;

          *equals = '\0';
          key = g_strstrip (line);
          value_string = g_strstrip (equals + 1);
          parsed = g_ascii_strtod (value_string, NULL);

          if (g_strcmp0 (key, "min_brightness") == 0)
            {
              if (parsed > CONFIG_VALUE_MAX || parsed < CONFIG_VALUE_MIN)
                {
                  min_invalid = TRUE;
                  invalid_min = parsed;
                }
              else
                {
                  min_value = parsed;
                }
            }
          else if (g_strcmp0 (key, "max_brightness") == 0)
            {
              if (parsed > CONFIG_VALUE_MAX || parsed < CONFIG_VALUE_MIN)
                {
                  max_invalid = TRUE;
                  invalid_max = parsed;
                }
              else
                {
                  max_value = parsed;
                }
            }
        }

      g_strfreev (lines);
      g_free (contents);
    }
  else
    {
      g_file_set_contents (path,
                           "min_brightness = 10\nmax_brightness = 300\n",
                           -1, NULL);
    }

  if (min_invalid)
    g_printerr ("xfce4-brightness-ctl: ignoring min_brightness = %g "
                "(must be between 5 and 1000)\n", invalid_min);

  if (max_invalid)
    g_printerr ("xfce4-brightness-ctl: ignoring max_brightness = %g "
                "(must be between 5 and 1000)\n", invalid_max);

  *min_percent = config_min_to_percent (min_value);
  *max_percent = config_max_to_percent (max_value);

  if (*max_percent < *min_percent)
    *max_percent = *min_percent;

  g_free (path);
}

static GHashTable *
load_state (void)
{
  GKeyFile *keyfile;
  GHashTable *state;
  gchar *path;

  state = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
  keyfile = g_key_file_new ();
  path = state_file_path ();

  if (g_key_file_load_from_file (keyfile, path, G_KEY_FILE_NONE, NULL))
    {
      gsize n_groups = 0;
      gchar **groups = g_key_file_get_groups (keyfile, &n_groups);
      gsize i;

      for (i = 0; i < n_groups; i++)
        {
          if (g_key_file_has_key (keyfile, groups[i], "brightness", NULL))
            {
              gint value = g_key_file_get_integer (keyfile, groups[i],
                                                   "brightness", NULL);

              g_hash_table_insert (state, g_strdup (groups[i]),
                                   GINT_TO_POINTER (value));
            }
        }

      g_strfreev (groups);
    }

  g_key_file_free (keyfile);
  g_free (path);

  return state;
}

static void
save_state (GHashTable *state)
{
  GKeyFile *keyfile;
  GHashTableIter iter;
  gpointer key, value;
  gchar *path;
  gchar *data;
  gsize length;

  keyfile = g_key_file_new ();
  g_hash_table_iter_init (&iter, state);

  while (g_hash_table_iter_next (&iter, &key, &value))
    {
      g_key_file_set_integer (keyfile, key, "brightness",
                              GPOINTER_TO_INT (value));
    }

  data = g_key_file_to_data (keyfile, &length, NULL);
  path = state_file_path ();
  g_file_set_contents (path, data, length, NULL);

  g_free (path);
  g_free (data);
  g_key_file_free (keyfile);
}

static GPtrArray *
detect_monitors (void)
{
  GPtrArray *monitors;
  Display *display;

  monitors = g_ptr_array_new_with_free_func (monitor_free);
  display = XOpenDisplay (NULL);

  if (display == NULL)
    {
      g_printerr ("xfce4-brightness-ctl: cannot open X display\n");
      return monitors;
    }

  {
    int event_base, error_base;

    if (!XRRQueryExtension (display, &event_base, &error_base))
      {
        g_printerr ("xfce4-brightness-ctl: XRandR extension is not available\n");
        XCloseDisplay (display);
        return monitors;
      }
  }

  {
    int major = 1, minor = 5;

    if (XRRQueryVersion (display, &major, &minor) &&
        (major > 1 || (major == 1 && minor >= 5)))
      {
        int nmonitors = 0;
        XRRMonitorInfo *mons;

        mons = XRRGetMonitors (display, DefaultRootWindow (display),
                               True, &nmonitors);

        if (mons != NULL)
          {
            int i;

            for (i = 0; i < nmonitors; i++)
              {
                char *name = XGetAtomName (display, mons[i].name);

                if (name != NULL && *name != '\0')
                  {
                    Monitor *monitor = g_new0 (Monitor, 1);

                    monitor->name = g_strdup (name);
                    g_ptr_array_add (monitors, monitor);
                  }

                if (name != NULL)
                  XFree (name);
              }

            XRRFreeMonitors (mons);
          }
      }
  }

  XCloseDisplay (display);

  return monitors;
}

static gboolean
apply_brightness (const gchar *name,
                  gint         value)
{
  gchar *brightness;
  gchar *argv[6];
  gint exit_status = 0;
  gboolean success;

  brightness = g_strdup_printf ("%.2f", value / 100.0);

  argv[0] = "xrandr";
  argv[1] = "--output";
  argv[2] = (gchar *) name;
  argv[3] = "--brightness";
  argv[4] = brightness;
  argv[5] = NULL;

  success = g_spawn_sync (NULL, argv, NULL,
                          G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL |
                          G_SPAWN_STDERR_TO_DEV_NULL,
                          NULL, NULL,
                          NULL, NULL,
                          &exit_status, NULL);

  g_free (brightness);

  if (!success || !g_spawn_check_wait_status (exit_status, NULL))
    {
      g_printerr ("xfce4-brightness-ctl: failed to set brightness for %s\n", name);
      return FALSE;
    }

  return TRUE;
}

static void
print_usage (void)
{
  g_printerr (
    "Usage: xfce4-brightness-ctl ACTION [MONITOR]\n"
    "\n"
    "Actions:\n"
    "  -5, down-5, down-large   decrease brightness by 5%%\n"
    "  -1, down-1, down         decrease brightness by 1%%\n"
    "  +1, up-1, up             increase brightness by 1%%\n"
    "  +5, up-5, up-large       increase brightness by 5%%\n"
    "\n"
    "If MONITOR is omitted, all connected monitors are changed.\n");
}

int
main (int argc, char **argv)
{
  gint delta = 0;
  const gchar *monitor_name = NULL;
  gint min_percent;
  gint max_percent;
  GHashTable *state;
  GPtrArray *monitors;
  gboolean changed = FALSE;
  gboolean any_failed = FALSE;
  guint i;

  if (argc < 2 ||
      g_strcmp0 (argv[1], "help") == 0 ||
      g_strcmp0 (argv[1], "--help") == 0 ||
      g_strcmp0 (argv[1], "-h") == 0)
    {
      print_usage ();
      return argc < 2 ? 1 : 0;
    }

  if (g_strcmp0 (argv[1], "-5") == 0 ||
      g_strcmp0 (argv[1], "down-5") == 0 ||
      g_strcmp0 (argv[1], "down-large") == 0)
    {
      delta = -5;
    }
  else if (g_strcmp0 (argv[1], "-1") == 0 ||
           g_strcmp0 (argv[1], "down-1") == 0 ||
           g_strcmp0 (argv[1], "down") == 0)
    {
      delta = -1;
    }
  else if (g_strcmp0 (argv[1], "+1") == 0 ||
           g_strcmp0 (argv[1], "up-1") == 0 ||
           g_strcmp0 (argv[1], "up") == 0)
    {
      delta = 1;
    }
  else if (g_strcmp0 (argv[1], "+5") == 0 ||
           g_strcmp0 (argv[1], "up-5") == 0 ||
           g_strcmp0 (argv[1], "up-large") == 0)
    {
      delta = 5;
    }
  else
    {
      g_printerr ("xfce4-brightness-ctl: unknown action '%s'\n", argv[1]);
      print_usage ();
      return 1;
    }

  if (argc >= 3)
    monitor_name = argv[2];

  load_config (&min_percent, &max_percent);
  state = load_state ();
  monitors = detect_monitors ();

  for (i = 0; i < monitors->len; i++)
    {
      Monitor *monitor = g_ptr_array_index (monitors, i);
      gpointer stored;
      gint current;
      gint value;

      if (monitor_name != NULL && g_strcmp0 (monitor->name, monitor_name) != 0)
        continue;

      stored = g_hash_table_lookup (state, monitor->name);
      current = stored != NULL ? GPOINTER_TO_INT (stored) : 100;
      current = CLAMP (current, min_percent, max_percent);
      value = CLAMP (current + delta, min_percent, max_percent);

      if (value != current && !apply_brightness (monitor->name, value))
        {
          any_failed = TRUE;
          continue;
        }

      g_hash_table_insert (state, g_strdup (monitor->name),
                           GINT_TO_POINTER (value));
      changed = TRUE;
    }

  if (monitor_name != NULL && !changed && !any_failed)
    {
      g_printerr ("xfce4-brightness-ctl: monitor '%s' not found or not connected\n",
                  monitor_name);
      any_failed = TRUE;
    }

  if (changed)
    save_state (state);

  g_ptr_array_free (monitors, TRUE);
  g_hash_table_destroy (state);

  return any_failed ? 1 : 0;
}
