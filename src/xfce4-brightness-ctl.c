#include <glib.h>
#include <glib/gstdio.h>

#include <X11/Xlib.h>
#include <X11/extensions/Xrandr.h>

#include <string.h>
#include <signal.h>
#include <unistd.h>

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

typedef struct
{
  gint small_increment;
  gint big_increment;
  gint default_brightness;
}
MonitorIncrements;

static GHashTable *monitor_increments = NULL;
static GHashTable *config_sections = NULL;
static gint default_small_increment = 1;
static gint default_big_increment = 5;
static gboolean wayland_backend = FALSE;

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
ensure_config_file (void)
{
  gchar *path;

  path = config_file_path ();

  if (!g_file_test (path, G_FILE_TEST_EXISTS))
    g_file_set_contents (path,
                         "min_brightness = 10\n"
                         "max_brightness = 300\n"
                         "small_increment = 1\n"
                         "big_increment = 5\n",
                         -1, NULL);

  g_free (path);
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
  GHashTable *increments;
  GHashTable *sections;
  gchar *section = NULL;
  gint def_small = 1;
  gint def_big = 5;

  path = config_file_path ();
  increments = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
  sections = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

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
          gchar *close;
          gdouble parsed;
          gint increment;

          if (*line == '\0' || *line == '#')
            continue;

          comment = strchr (line, '#');

          if (comment != NULL)
            *comment = '\0';

          line = g_strstrip (line);

          if (*line == '\0')
            continue;

          if (*line == '[')
            {
              close = strchr (line, ']');

              if (close != NULL)
                {
                  gchar *name;

                  *close = '\0';
                  name = g_strstrip (line + 1);

                  g_free (section);
                  section = (*name != '\0') ? g_strdup (name) : NULL;

                  if (section != NULL)
                    g_hash_table_add (sections, g_strdup (section));
                }

              continue;
            }

          equals = strchr (line, '=');

          if (equals == NULL)
            continue;

          *equals = '\0';
          key = g_strstrip (line);
          value_string = g_strstrip (equals + 1);
          parsed = g_ascii_strtod (value_string, NULL);
          increment = (gint) parsed;

          if (section == NULL)
            {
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
              else if (g_strcmp0 (key, "small_increment") == 0)
                {
                  if (increment > 0)
                    def_small = increment;
                }
              else if (g_strcmp0 (key, "big_increment") == 0)
                {
                  if (increment > 0)
                    def_big = increment;
                }
            }
          else
            {
              MonitorIncrements *inc;

              inc = g_hash_table_lookup (increments, section);

              if (inc == NULL)
                {
                  inc = g_new0 (MonitorIncrements, 1);
                  inc->small_increment = def_small;
                  inc->big_increment = def_big;
                  inc->default_brightness = 100;
                  g_hash_table_insert (increments, g_strdup (section), inc);
                }

              if (g_strcmp0 (key, "small_increment") == 0)
                {
                  if (increment > 0)
                    inc->small_increment = increment;
                }
              else if (g_strcmp0 (key, "big_increment") == 0)
                {
                  if (increment > 0)
                    inc->big_increment = increment;
                }
              else if (g_strcmp0 (key, "default_brightness") == 0)
                {
                  if (increment >= CONFIG_VALUE_MIN && increment <= CONFIG_VALUE_MAX)
                    inc->default_brightness = increment;
                }
            }
        }

      g_strfreev (lines);
      g_free (contents);
    }

  g_free (section);

  if (monitor_increments != NULL)
    g_hash_table_destroy (monitor_increments);

  if (config_sections != NULL)
    g_hash_table_destroy (config_sections);

  monitor_increments = increments;
  config_sections = sections;
  default_small_increment = def_small;
  default_big_increment = def_big;

  if (min_invalid)
    g_printerr ("xfce4-brightness-ctl: ignoring min_brightness = %g "
                "(must be between 5 and 1000)\n", invalid_min);

  if (max_invalid)
    g_printerr ("xfce4-brightness-ctl: ignoring max_brightness = %g "
                "(must be between 5 and 1000)\n", invalid_max);

  *min_percent = config_min_to_percent (min_value);
  *max_percent = config_max_to_percent (max_value);

  if (wayland_backend)
    {
      if (*min_percent > 100)
        *min_percent = 100;

      if (*max_percent > 100)
        *max_percent = 100;
    }

  if (*max_percent < *min_percent)
    *max_percent = *min_percent;

  g_free (path);
}

static void
ensure_monitor_sections (GPtrArray *monitors)
{
  GString *append = NULL;
  gchar *path;
  gchar *old = NULL;
  gsize old_length = 0;
  GString *all;
  guint i;

  if (config_sections == NULL)
    return;

  for (i = 0; i < monitors->len; i++)
    {
      Monitor *mon = g_ptr_array_index (monitors, i);
      MonitorIncrements *inc;

      if (g_hash_table_contains (config_sections, mon->name))
        continue;

      if (append == NULL)
        append = g_string_new (NULL);

      g_string_append_printf (append,
                              "\n[%s]\n"
                              "# small_increment = %d\n"
                              "# big_increment = %d\n"
                              "# default_brightness = 100\n",
                              mon->name, default_small_increment,
                              default_big_increment);

      g_hash_table_add (config_sections, g_strdup (mon->name));

      inc = g_new0 (MonitorIncrements, 1);
      inc->small_increment = default_small_increment;
      inc->big_increment = default_big_increment;
      inc->default_brightness = 100;
      g_hash_table_insert (monitor_increments, g_strdup (mon->name), inc);
    }

  if (append == NULL)
    return;

  path = config_file_path ();
  all = g_string_new (NULL);

  if (g_file_get_contents (path, &old, &old_length, NULL))
    {
      g_string_append_len (all, old, old_length);
      g_free (old);
    }

  g_string_append_len (all, append->str, append->len);
  g_file_set_contents (path, all->str, all->len, NULL);

  g_string_free (all, TRUE);
  g_string_free (append, TRUE);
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

  if (wayland_backend)
    {
      Monitor *monitor = g_new0 (Monitor, 1);

      monitor->name = g_strdup ("Display");
      g_ptr_array_add (monitors, monitor);

      return monitors;
    }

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
pid_is_running (GPid pid)
{
  return pid > 0 && kill (pid, 0) == 0;
}

static gboolean
pid_is_wl_gammactl (GPid pid)
{
  gchar *path;
  gchar *contents = NULL;
  gboolean match;

  if (!pid_is_running (pid))
    return FALSE;

  path = g_strdup_printf ("/proc/%d/comm", (gint) pid);
  match = (g_file_get_contents (path, &contents, NULL, NULL) &&
           contents != NULL &&
           g_str_has_prefix (contents, "wl-gammactl"));

  g_free (contents);
  g_free (path);

  return match;
}

static gboolean
detect_wayland_backend (void)
{
  const gchar *session;
  const gchar *wayland_display;
  gchar *tool;
  gboolean wayland = FALSE;

  session = g_getenv ("XDG_SESSION_TYPE");
  wayland_display = g_getenv ("WAYLAND_DISPLAY");

  if ((session != NULL && g_ascii_strcasecmp (session, "wayland") == 0) ||
      (wayland_display != NULL && *wayland_display != '\0'))
    wayland = TRUE;

  if (!wayland)
    return FALSE;

  tool = g_find_program_in_path ("wl-gammactl");

  if (tool == NULL)
    return FALSE;

  g_free (tool);
  return TRUE;
}

static gboolean
wayland_gamma_apply (gint value)
{
  gchar *dir;
  gchar *pid_path;
  gchar *contents = NULL;
  GPid old_pid = 0;
  gint old_value = -1;
  gchar *brightness;
  gchar *argv[8];
  GPid new_pid = 0;
  GError *error = NULL;
  gboolean success;
  gint i;

  dir = config_dir ();
  pid_path = g_build_filename (dir, "wayland-gamma.pid", NULL);

  if (g_file_get_contents (pid_path, &contents, NULL, NULL))
    {
      gchar **parts = g_strsplit (contents, " ", 2);

      if (parts[0] != NULL && *parts[0] != '\0')
        old_pid = (GPid) g_ascii_strtoll (parts[0], NULL, 10);

      if (parts[1] != NULL && *parts[1] != '\0')
        old_value = (gint) g_ascii_strtoll (parts[1], NULL, 10);

      g_strfreev (parts);
      g_free (contents);
    }

  if (pid_is_wl_gammactl (old_pid))
    {
      if (old_value == value)
        {
          g_free (pid_path);
          g_free (dir);
          return TRUE;
        }

      kill (old_pid, SIGTERM);

      for (i = 0; i < 50 && pid_is_running (old_pid); i++)
        g_usleep (10000);

      if (pid_is_running (old_pid))
        kill (old_pid, SIGKILL);
    }

  brightness = g_strdup_printf ("%.3f", value / 100.0);

  argv[0] = "wl-gammactl";
  argv[1] = "-c";
  argv[2] = "1";
  argv[3] = "-b";
  argv[4] = brightness;
  argv[5] = "-g";
  argv[6] = "1";
  argv[7] = NULL;

  success = g_spawn_async (NULL, argv, NULL,
                           G_SPAWN_SEARCH_PATH |
                           G_SPAWN_STDOUT_TO_DEV_NULL |
                           G_SPAWN_STDERR_TO_DEV_NULL,
                           NULL, NULL, &new_pid, &error);

  if (success)
    {
      gchar *line = g_strdup_printf ("%d %d\n", (gint) new_pid, value);

      g_file_set_contents (pid_path, line, -1, NULL);
      g_free (line);
    }
  else
    {
      g_printerr ("xfce4-brightness-ctl: failed to launch wl-gammactl: %s\n",
                  error != NULL ? error->message : "unknown error");
      g_clear_error (&error);
    }

  g_free (brightness);
  g_free (pid_path);
  g_free (dir);

  return success;
}

static gboolean
apply_brightness (const gchar *name,
                  gint         value)
{
  gchar *brightness;

  if (wayland_backend)
    return wayland_gamma_apply (value);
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
    "  down         decrease by the monitor's small_increment\n"
    "  down-large   decrease by the monitor's big_increment\n"
    "  up           increase by the monitor's small_increment\n"
    "  up-large     increase by the monitor's big_increment\n"
    "\n"
    "If MONITOR is omitted, all connected monitors are changed.\n");
}

int
main (int argc, char **argv)
{
  gint direction = 0;
  gboolean big = FALSE;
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

  if (g_strcmp0 (argv[1], "down") == 0)
    {
      direction = -1;
      big = FALSE;
    }
  else if (g_strcmp0 (argv[1], "down-large") == 0 ||
           g_strcmp0 (argv[1], "down-big") == 0)
    {
      direction = -1;
      big = TRUE;
    }
  else if (g_strcmp0 (argv[1], "up") == 0)
    {
      direction = 1;
      big = FALSE;
    }
  else if (g_strcmp0 (argv[1], "up-large") == 0 ||
           g_strcmp0 (argv[1], "up-big") == 0)
    {
      direction = 1;
      big = TRUE;
    }
  else
    {
      g_printerr ("xfce4-brightness-ctl: unknown action '%s'\n", argv[1]);
      print_usage ();
      return 1;
    }

  if (argc >= 3)
    monitor_name = argv[2];

  wayland_backend = detect_wayland_backend ();
  ensure_config_file ();
  load_config (&min_percent, &max_percent);
  state = load_state ();
  monitors = detect_monitors ();
  ensure_monitor_sections (monitors);

  for (i = 0; i < monitors->len; i++)
    {
      Monitor *monitor = g_ptr_array_index (monitors, i);
      MonitorIncrements *increments;
      gpointer stored;
      gint small_increment;
      gint big_increment;
      gint delta;
      gint current;
      gint value;

      if (monitor_name != NULL && g_strcmp0 (monitor->name, monitor_name) != 0)
        continue;

      increments = monitor_increments != NULL
                   ? g_hash_table_lookup (monitor_increments, monitor->name)
                   : NULL;
      small_increment = increments != NULL
                        ? increments->small_increment
                        : default_small_increment;
      big_increment = increments != NULL
                      ? increments->big_increment
                      : default_big_increment;
      delta = direction * (big ? big_increment : small_increment);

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
