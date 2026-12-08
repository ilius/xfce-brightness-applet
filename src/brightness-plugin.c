/*
 * xfce4-brightness-applet - Xfce4 panel plugin
 *
 * The applet shows one row per monitor. Each row has -big, -small, +small and
 * +big buttons whose increments come from config.toml, plus a percentage
 * label. A final row provides Reset all and Open config.
 *
 * Brightness is persisted in a shared GKeyFile so multiple applet instances
 * agree on the same values. User configuration is loaded from config.toml and
 * is only created when a user action explicitly asks for it.
 *
 * Backends:
 *   X11      - monitor discovery with XRandR and gamma-ramp writes per active
 *              CRTC, with an `xrandr --brightness` fallback for application.
 *   Wayland  - wlr-gamma-control through a shared wl-gammactl process. Since
 *              wl-gammactl controls all outputs, Wayland exposes one Display row.
 */

#ifdef HAVE_CONFIG_H
#include <config.h>
#endif

#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <libxfce4panel/libxfce4panel.h>
#include <libxfce4util/libxfce4util.h>

#ifdef GDK_WINDOWING_X11
#include <gdk/gdkx.h>
#include <X11/Xlib.h>
#include <X11/extensions/Xrandr.h>
#endif

#include <string.h>
#include <signal.h>
#include <unistd.h>

#define BRIGHTNESS_PERCENT_MAX 1000
#define MIN_BRIGHTNESS_DEFAULT 10.0
#define MAX_BRIGHTNESS_DEFAULT 300.0
#define CONFIG_VALUE_MAX 1000.0
#define CONFIG_VALUE_MIN 5.0

/* Effective limits after reading config.toml. */
static gint min_brightness_percent = 10;
static gint max_brightness_percent = 300;
/* Pending config warning text and whether it was already shown for this file. */
static gchar *config_warning = NULL;
static gboolean config_warning_shown = FALSE;
/* Last seen config mtime, used to re-arm warnings after edits. */
static gint64 config_mtime = 0;
static gboolean config_mtime_valid = FALSE;

/* One monitor discovered from the display server. */
typedef struct {
	gchar *name; /* xrandr output/monitor name */
	gboolean primary;
	gboolean has_geometry; /* geometry is valid (X11 fast path) */
	gint x;
	gint y;
	gint width;
	gint height;
} MonitorInfo;

/* Per-monitor values from a [MONITOR] config.toml section. */
typedef struct {
	gint small_increment;
	gint big_increment;
	gint default_brightness; /* used by Reset all */
} MonitorIncrements;

/* Parsed per-monitor increments (name -> MonitorIncrements). */
static GHashTable *monitor_increments = NULL;
/* Names of sections that already exist in config.toml. */
static GHashTable *config_sections = NULL;
/* Root-level increment defaults from config.toml. */
static gint default_small_increment = 1;
static gint default_big_increment = 5;
/* TRUE when the wl-gammactl Wayland backend is active. */
static gboolean wayland_backend = FALSE;

/* Widgets and state belonging to one monitor row. */
typedef struct {
	gchar *name;
	gint brightness;  /* last value applied to this monitor */
	GtkWidget *label; /* percentage label in the row */
} MonitorRow;

/* Closure data for one brightness increment button. */
typedef struct {
	gint delta; /* signed percentage change */
	MonitorRow *row;
	struct _PluginData *pd;
} StepButton;

/* All state owned by one applet instance. */
typedef struct _PluginData {
	XfcePanelPlugin *plugin;
	GtkWidget *button;			/* applet toggle button */
	GtkWidget *popup;			/* separate popup GtkWindow */
	GtkWidget *content;			/* vertical box holding rows */
	GtkSizeGroup *groups[6];	/* column alignment: name, 4 buttons, label */
	GPtrArray *rows;			/* MonitorRow* */
	GHashTable *persisted;		/* monitor name -> brightness percent */
	GHashTable *known_monitors; /* set of monitors seen last sync */
	gchar *state_path;
	GdkDisplay *display;
	guint sync_timeout;	   /* debounce source for monitor changes */
	guint startup_timer;   /* periodic enforcement source */
	gboolean grabbed;	   /* GTK grab fallback in use */
	gboolean seat_grabbed; /* GDK seat grab in use */
	gboolean syncing;	   /* guard against recursive toggle updates */
	gboolean popup_above;  /* popup is placed above the applet */
} PluginData;

/* -------------------------------------------------------------------------
 * Forward declarations
 * ------------------------------------------------------------------------- */

static void apply_brightness(const gchar *name, gint value);
static void sync_monitors(PluginData *pd, gboolean apply_all);
static void position_popup(PluginData *pd);
static void save_persisted(PluginData *pd);
static gboolean reload_shared(PluginData *pd);
static void load_config(void);
static void maybe_warn_config(PluginData *pd);
static gchar *config_file_path(void);
static void on_reset_all_clicked(GtkButton *button, gpointer user_data);
static void on_open_config_clicked(GtkButton *button, gpointer user_data);
static void ensure_monitor_sections(GPtrArray *monitors);
static void ensure_config(void);
static gboolean wayland_gamma_apply(gint value);
static gboolean detect_wayland_backend(void);

/* -------------------------------------------------------------------------
 * Monitor discovery
 * ------------------------------------------------------------------------- */

/* Free a MonitorInfo allocated by detect_monitors(). */
static void monitor_info_free(gpointer data) {
	MonitorInfo *mon = data;

	g_free(mon->name);
	g_free(mon);
}

/* Free a MonitorRow and the name it owns. */
static void monitor_row_free(gpointer data) {
	MonitorRow *row = data;

	g_free(row->name);
	g_free(row);
}

/* Enumerate connected monitors.
 *
 * On X11 this uses XRRGetMonitors (fast path) and falls back to parsing
 * `xrandr` output. On Wayland a single pseudo-monitor named "Display" is
 * returned because wl-gammactl controls all outputs at once. The resulting
 * array is ordered primary-first. */
static GPtrArray *detect_monitors(void) {
	GPtrArray *monitors = g_ptr_array_new_with_free_func(monitor_info_free);
	gchar *output = NULL;
	gchar **lines;
	GError *error = NULL;
	guint i;

	/* wl-gammactl applies its gamma table to every output, so Wayland has a
	 * single logical row instead of per-monitor rows. */
	if (wayland_backend) {
		MonitorInfo *mon = g_new0(MonitorInfo, 1);

		mon->name = g_strdup("Display");
		mon->primary = TRUE;
		g_ptr_array_add(monitors, mon);

		return monitors;
	}

#ifdef GDK_WINDOWING_X11
	/* Fast path: query XRandR directly instead of spawning xrandr. */
	{
		GdkDisplay *gdk_display = gdk_display_get_default();

		if (gdk_display != NULL && GDK_IS_X11_DISPLAY(gdk_display)) {
			Display *xdisplay = GDK_DISPLAY_XDISPLAY(gdk_display);
			int event_base, error_base;

			if (XRRQueryExtension(xdisplay, &event_base, &error_base)) {
				int major = 1, minor = 5;

				if (XRRQueryVersion(xdisplay, &major, &minor) && (major > 1 || (major == 1 && minor >= 5))) {
					int nmonitors = 0;
					XRRMonitorInfo *mons;

					mons = XRRGetMonitors(xdisplay, DefaultRootWindow(xdisplay), True, &nmonitors);

					if (mons != NULL) {
						int j;

						for (j = 0; j < nmonitors; j++) {
							char *name = XGetAtomName(xdisplay, mons[j].name);
							MonitorInfo *mon = g_new0(MonitorInfo, 1);

							mon->name = g_strdup(name != NULL ? name : "");
							mon->primary = mons[j].primary != 0;
							mon->has_geometry = TRUE;
							mon->x = mons[j].x;
							mon->y = mons[j].y;
							mon->width = mons[j].width;
							mon->height = mons[j].height;

							if (name != NULL)
								XFree(name);

							if (mon->name[0] != '\0')
								g_ptr_array_add(monitors, mon);
							else {
								g_free(mon->name);
								g_free(mon);
							}
						}

						XRRFreeMonitors(mons);
					}
				}
			}
		}
	}
#endif

	/* Fallback for X servers without a usable XRandR fast path. */
	if (monitors->len == 0 && g_spawn_command_line_sync("xrandr --listmonitors", &output, NULL, NULL, &error)) {
		lines = g_strsplit(output, "\n", -1);

		for (i = 0; lines[i] != NULL; i++) {
			gchar *line = g_strstrip(lines[i]);
			gchar **tokens;
			guint j;

			if (*line == '\0' || g_str_has_prefix(line, "Monitors:"))
				continue;

			tokens = g_strsplit_set(line, " \t", -1);

			for (j = 0; tokens[j] != NULL; j++) {
				const gchar *token = tokens[j];

				if (*token != '+')
					continue;

				{
					const gchar *p = token + 1;
					MonitorInfo *mon = g_new0(MonitorInfo, 1);

					if (*p == '*') {
						mon->primary = TRUE;
						p++;
					}

					mon->name = g_strdup(p);
					g_ptr_array_add(monitors, mon);
				}

				break;
			}

			g_strfreev(tokens);
		}

		g_strfreev(lines);
		g_free(output);
	} else {
		g_clear_error(&error);
	}

	if (monitors->len == 0) {
		if (g_spawn_command_line_sync("xrandr --query", &output, NULL, NULL, NULL)) {
			lines = g_strsplit(output, "\n", -1);

			for (i = 0; lines[i] != NULL; i++) {
				gchar *line = g_strstrip(lines[i]);
				gchar **tokens;

				if (!g_str_has_suffix(line, " connected") && strstr(line, " connected ") == NULL)
					continue;

				tokens = g_strsplit_set(line, " \t", -1);

				if (tokens[0] != NULL && *tokens[0] != '\0') {
					MonitorInfo *mon = g_new0(MonitorInfo, 1);

					mon->name = g_strdup(tokens[0]);
					mon->primary =
						(strstr(line, " primary ") != NULL || g_str_has_prefix(line + strlen(tokens[0]), " primary"));

					g_ptr_array_add(monitors, mon);
				}

				g_strfreev(tokens);
			}

			g_strfreev(lines);
			g_free(output);
		}
	}

	if (monitors->len > 1) {
		GPtrArray *sorted = g_ptr_array_new_with_free_func(monitor_info_free);

		for (i = 0; i < monitors->len; i++) {
			MonitorInfo *mon = g_ptr_array_index(monitors, i);

			if (mon->primary) {
				MonitorInfo *copy = g_new0(MonitorInfo, 1);

				copy->name = g_strdup(mon->name);
				copy->primary = TRUE;
				copy->has_geometry = mon->has_geometry;
				copy->x = mon->x;
				copy->y = mon->y;
				copy->width = mon->width;
				copy->height = mon->height;
				g_ptr_array_add(sorted, copy);
			}
		}

		for (i = 0; i < monitors->len; i++) {
			MonitorInfo *mon = g_ptr_array_index(monitors, i);

			if (!mon->primary) {
				MonitorInfo *copy = g_new0(MonitorInfo, 1);

				copy->name = g_strdup(mon->name);
				copy->primary = FALSE;
				copy->has_geometry = mon->has_geometry;
				copy->x = mon->x;
				copy->y = mon->y;
				copy->width = mon->width;
				copy->height = mon->height;
				g_ptr_array_add(sorted, copy);
			}
		}

		g_ptr_array_free(monitors, TRUE);
		monitors = sorted;
	}

	return monitors;
}

#ifdef GDK_WINDOWING_X11
/* ----------------------------- X11 backend ----------------------------- */

/* Apply a brightness factor to one X11 output.
 *
 * Only the output's currently assigned CRTC is touched. Iterating over
 * output->crtcs would also modify inactive/clone CRTCs and, on some drivers,
 * make multiple monitors overwrite each other. The existing gamma ramp is
 * compared first so an unchanged value does not cause a needless write.
 * Returns FALSE if the output could not be found. */
static gboolean x11_apply_brightness(const gchar *name, gint value) {
	GdkDisplay *gdk_display;
	Display *xdisplay;
	Window root;
	XRRScreenResources *resources;
	XRROutputInfo *output = NULL;
	gdouble brightness;
	gint o;

	gdk_display = gdk_display_get_default();

	if (gdk_display == NULL || !GDK_IS_X11_DISPLAY(gdk_display))
		return FALSE;

	xdisplay = GDK_DISPLAY_XDISPLAY(gdk_display);
	root = DefaultRootWindow(xdisplay);
	resources = XRRGetScreenResourcesCurrent(xdisplay, root);

	if (resources == NULL)
		return FALSE;

	for (o = 0; o < resources->noutput; o++) {
		XRROutputInfo *info;

		info = XRRGetOutputInfo(xdisplay, resources, resources->outputs[o]);

		if (info == NULL)
			continue;

		if (info->name != NULL && g_strcmp0(info->name, name) == 0) {
			output = info;
			break;
		}

		XRRFreeOutputInfo(info);
	}

	if (output == NULL) {
		XRRFreeScreenResources(resources);
		return FALSE;
	}

	brightness = value / 100.0;

	for (o = 0; o < output->ncrtc; o++) {
		RRCrtc crtc = output->crtcs[o];

		/* Ignore possible/clone CRTCs: writing those can overwrite another
		 * monitor's gamma ramp and make the displays fight each other. */
		if (crtc != output->crtc)
			continue;

		gint size;
		gint i;
		gboolean needs_update = FALSE;
		XRRCrtcGamma *gamma;

		size = XRRGetCrtcGammaSize(xdisplay, crtc);

		if (size < 2)
			continue;

		gamma = XRRGetCrtcGamma(xdisplay, crtc);

		if (gamma == NULL || gamma->size != size) {
			if (gamma != NULL)
				XRRFreeGamma(gamma);

			gamma = XRRAllocGamma(size);
			needs_update = TRUE;
		} else {
			for (i = 0; i < size; i++) {
				gdouble v = ((gdouble)i / (size - 1)) * brightness;
				guint16 expected;

				/* Truncate like xrandr does; rounding would differ by one and
				 * make the periodic comparison rewrite the ramp every time. */
				v = CLAMP(v, 0.0, 1.0);
				expected = (guint16)(v * 65535.0);

				if (gamma->red[i] != expected || gamma->green[i] != expected || gamma->blue[i] != expected) {
					needs_update = TRUE;
					break;
				}
			}
		}

		if (needs_update) {
			for (i = 0; i < size; i++) {
				gdouble v = ((gdouble)i / (size - 1)) * brightness;
				guint16 channel;

				v = CLAMP(v, 0.0, 1.0);
				channel = (guint16)(v * 65535.0);
				gamma->red[i] = channel;
				gamma->green[i] = channel;
				gamma->blue[i] = channel;
			}

			XRRSetCrtcGamma(xdisplay, crtc, gamma);
		}

		XRRFreeGamma(gamma);
	}

	XRRFreeOutputInfo(output);
	XRRFreeScreenResources(resources);
	XFlush(xdisplay);

	return TRUE;
}
#endif

/* Set brightness for one monitor through the active backend.
 *
 * Wayland uses wl-gammactl, X11 writes the CRTC gamma ramp directly and only
 * falls back to spawning `xrandr` if the direct call fails. */
static void apply_brightness(const gchar *name, gint value) {
	gchar *brightness;
	gchar *path;
	const gchar *argv[6];

	value = CLAMP(value, min_brightness_percent, max_brightness_percent);

	if (wayland_backend) {
		wayland_gamma_apply(value);
		return;
	}

#ifdef GDK_WINDOWING_X11
	if (x11_apply_brightness(name, value))
		return;
#endif

	brightness = g_strdup_printf("%.2f", value / 100.0);
	path = g_find_program_in_path("xrandr");

	if (path != NULL) {
		argv[0] = "xrandr";
		argv[1] = "--output";
		argv[2] = name;
		argv[3] = "--brightness";
		argv[4] = brightness;
		argv[5] = NULL;

		g_spawn_async(NULL, (gchar **)argv, NULL,
					  G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL,
					  NULL);
	}

	g_free(path);
	g_free(brightness);
}

/* -------------------------------------------------------------------------
 * Per-monitor rows and actions
 * ------------------------------------------------------------------------- */

/* Clamp, apply, persist and display a new brightness for one row. */
static void set_brightness(PluginData *pd, MonitorRow *row, gint value) {
	gchar *text;

	value = CLAMP(value, min_brightness_percent, max_brightness_percent);

	if (value == row->brightness)
		return;

	row->brightness = value;
	apply_brightness(row->name, value);

	g_hash_table_insert(pd->persisted, g_strdup(row->name), GINT_TO_POINTER(value));
	save_persisted(pd);

	text = g_strdup_printf("%d%%", value);
	gtk_label_set_text(GTK_LABEL(row->label), text);
	g_free(text);
}

/* Handle one of the four per-monitor increment buttons. */
static void on_step_clicked(GtkButton *button, gpointer user_data) {
	StepButton *step = user_data;

	(void)button;

	ensure_config();
	maybe_warn_config(step->pd);
	set_brightness(step->pd, step->row, step->row->brightness + step->delta);
}

/* Release the per-button StepButton data attached via g_signal_connect_data(). */
static void step_button_free(gpointer data, GClosure *closure) {
	(void)closure;

	g_free(data);
}

/* Create a small icon button that adjusts a monitor row by delta percent. */
static GtkWidget *make_step_button(PluginData *pd, MonitorRow *row, gint delta, const gchar *icon_name,
								   const gchar *tooltip) {
	GtkWidget *button;
	GtkWidget *image;
	StepButton *step;

	button = gtk_button_new();
	gtk_button_set_relief(GTK_BUTTON(button), GTK_RELIEF_NONE);
	gtk_widget_set_focus_on_click(button, FALSE);

	image = gtk_image_new_from_resource(icon_name);
	gtk_image_set_pixel_size(GTK_IMAGE(image), 18);
	gtk_button_set_image(GTK_BUTTON(button), image);

	gtk_widget_set_tooltip_text(button, tooltip);

	step = g_new0(StepButton, 1);
	step->delta = delta;
	step->row = row;
	step->pd = pd;

	g_object_set_data(G_OBJECT(button), "brightness-plugin-data", pd);
	g_signal_connect_data(button, "clicked", G_CALLBACK(on_step_clicked), step, step_button_free, 0);

	return button;
}

/* Destroy all popup children (monitor rows and action row). */
static void clear_rows(PluginData *pd) {
	GList *children, *l;

	children = gtk_container_get_children(GTK_CONTAINER(pd->content));

	for (l = children; l != NULL; l = l->next)
		gtk_widget_destroy(GTK_WIDGET(l->data));

	g_list_free(children);

	if (pd->rows != NULL)
		g_ptr_array_free(pd->rows, TRUE);

	pd->rows = NULL;
}

/* Reset every monitor to its configured default_brightness. */
static void on_reset_all_clicked(GtkButton *button, gpointer user_data) {
	PluginData *pd = user_data;
	guint i;

	(void)button;

	ensure_config();
	maybe_warn_config(pd);

	if (pd->rows == NULL)
		return;

	for (i = 0; i < pd->rows->len; i++) {
		MonitorRow *row = g_ptr_array_index(pd->rows, i);
		MonitorIncrements *inc;
		gint target = 100;

		inc = monitor_increments != NULL ? g_hash_table_lookup(monitor_increments, row->name) : NULL;

		if (inc != NULL)
			target = inc->default_brightness;

		set_brightness(pd, row, target);
	}
}

/* Ensure the config exists, then open it with the default text editor. */
static void on_open_config_clicked(GtkButton *button, gpointer user_data) {
	gchar *path;
	gchar *uri;
	GError *error = NULL;

	(void)button;
	(void)user_data;

	ensure_config();
	path = config_file_path();
	uri = g_filename_to_uri(path, NULL, NULL);

	if (uri != NULL) {
		if (!g_app_info_launch_default_for_uri(uri, NULL, &error)) {
			gchar *argv[3];

			argv[0] = "xdg-open";
			argv[1] = path;
			argv[2] = NULL;
			g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);

			g_clear_error(&error);
		}

		g_free(uri);
	}

	g_free(path);
}

/* Order rows so the applet's monitor comes first, then the primary monitor.
 *
 * When the popup is shown above the applet the array is reversed so the
 * applet's monitor remains closest to the applet. */
static void order_monitors_for_display(PluginData *pd, GPtrArray *monitors) {
	GdkWindow *window;
	GtkAllocation alloc;
	gint origin_x, origin_y;
	gint point_x, point_y;
	gint current = -1;
	guint i;

	/* Find the monitor whose screen rectangle contains the applet. */
	window = gtk_widget_get_window(pd->button);

	if (window != NULL) {
		gdk_window_get_origin(window, &origin_x, &origin_y);
		gtk_widget_get_allocation(pd->button, &alloc);

		point_x = origin_x + alloc.x + alloc.width / 2;
		point_y = origin_y + alloc.y + alloc.height / 2;

		for (i = 0; i < monitors->len; i++) {
			MonitorInfo *mon = g_ptr_array_index(monitors, i);

			if (mon->has_geometry && point_x >= mon->x && point_x < mon->x + mon->width && point_y >= mon->y &&
				point_y < mon->y + mon->height) {
				current = i;
				break;
			}
		}
	}

	if (current > 0) {
		MonitorInfo *mon = g_ptr_array_steal_index(monitors, current);

		g_ptr_array_insert(monitors, 0, mon);
	}

	/* When the popup opens above the applet, reverse the rows so the applet's
	 * monitor stays nearest to it. */
	if (pd->popup_above) {
		for (i = 0; i < monitors->len / 2; i++) {
			gpointer first = g_ptr_array_index(monitors, i);
			gpointer last = g_ptr_array_index(monitors, monitors->len - 1 - i);

			monitors->pdata[i] = last;
			monitors->pdata[monitors->len - 1 - i] = first;
		}
	}
}

/* Build the bottom/top action bar with Reset all and Open config. */
static GtkWidget *create_action_row(PluginData *pd) {
	GtkWidget *actions;
	GtkWidget *reset_button;
	GtkWidget *config_button;

	actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
	gtk_widget_set_margin_top(actions, pd->popup_above ? 0 : 6);
	gtk_widget_set_margin_bottom(actions, pd->popup_above ? 6 : 0);
	gtk_box_set_homogeneous(GTK_BOX(actions), TRUE);

	reset_button = gtk_button_new_with_label("Reset all");
	config_button = gtk_button_new_with_label("Open config");

	gtk_box_pack_start(GTK_BOX(actions), reset_button, TRUE, TRUE, 0);
	gtk_box_pack_start(GTK_BOX(actions), config_button, TRUE, TRUE, 0);

	g_signal_connect(reset_button, "clicked", G_CALLBACK(on_reset_all_clicked), pd);
	g_signal_connect(config_button, "clicked", G_CALLBACK(on_open_config_clicked), pd);

	return actions;
}

/* Recreate the monitor rows from the current monitor list and state. */
static void build_rows(PluginData *pd, GHashTable *brightness) {
	GPtrArray *monitors;
	GtkWidget *actions;
	guint i;

	clear_rows(pd);

	actions = create_action_row(pd);

	/* The action bar moves to the top when the popup is above the applet. */
	if (pd->popup_above)
		gtk_box_pack_start(GTK_BOX(pd->content), actions, FALSE, FALSE, 0);

	pd->rows = g_ptr_array_new_with_free_func(monitor_row_free);
	monitors = detect_monitors();
	order_monitors_for_display(pd, monitors);

	for (i = 0; i < monitors->len; i++) {
		MonitorInfo *mon = g_ptr_array_index(monitors, i);
		MonitorRow *row = g_new0(MonitorRow, 1);
		MonitorIncrements *increments;
		GtkWidget *hbox;
		GtkWidget *button;
		gpointer stored;
		gchar *text;
		gchar *tooltip;
		gint small_increment;
		gint big_increment;

		row->name = g_strdup(mon->name);
		stored = g_hash_table_lookup(brightness, row->name);
		row->brightness = stored != NULL ? GPOINTER_TO_INT(stored) : 100;
		row->brightness = CLAMP(row->brightness, min_brightness_percent, max_brightness_percent);

		increments = monitor_increments != NULL ? g_hash_table_lookup(monitor_increments, row->name) : NULL;
		small_increment = increments != NULL ? increments->small_increment : default_small_increment;
		big_increment = increments != NULL ? increments->big_increment : default_big_increment;

		hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);

		{
			GtkWidget *name_label = gtk_label_new(row->name);

			gtk_label_set_xalign(GTK_LABEL(name_label), 1.0);
			gtk_widget_set_margin_start(name_label, 6);
			gtk_widget_set_margin_end(name_label, 8);
			gtk_box_pack_start(GTK_BOX(hbox), name_label, FALSE, FALSE, 0);
			gtk_size_group_add_widget(pd->groups[0], name_label);
		}

		tooltip = g_strdup_printf("Decrease brightness by %d%%", big_increment);
		button = make_step_button(pd, row, -big_increment, "/org/xfce/brightness/icons/minus-5.png", tooltip);
		g_free(tooltip);
		gtk_box_pack_start(GTK_BOX(hbox), button, FALSE, FALSE, 0);
		gtk_size_group_add_widget(pd->groups[1], button);

		tooltip = g_strdup_printf("Decrease brightness by %d%%", small_increment);
		button = make_step_button(pd, row, -small_increment, "/org/xfce/brightness/icons/minus-1.png", tooltip);
		g_free(tooltip);
		gtk_box_pack_start(GTK_BOX(hbox), button, FALSE, FALSE, 0);
		gtk_size_group_add_widget(pd->groups[2], button);

		row->label = gtk_label_new(NULL);
		text = g_strdup_printf("%d%%", row->brightness);
		gtk_label_set_text(GTK_LABEL(row->label), text);
		g_free(text);
		gtk_label_set_xalign(GTK_LABEL(row->label), 0.5);
		gtk_label_set_width_chars(GTK_LABEL(row->label), 5);
		gtk_box_pack_start(GTK_BOX(hbox), row->label, TRUE, TRUE, 0);
		gtk_size_group_add_widget(pd->groups[3], row->label);

		tooltip = g_strdup_printf("Increase brightness by %d%%", small_increment);
		button = make_step_button(pd, row, small_increment, "/org/xfce/brightness/icons/plus-1.png", tooltip);
		g_free(tooltip);
		gtk_box_pack_start(GTK_BOX(hbox), button, FALSE, FALSE, 0);
		gtk_size_group_add_widget(pd->groups[4], button);

		tooltip = g_strdup_printf("Increase brightness by %d%%", big_increment);
		button = make_step_button(pd, row, big_increment, "/org/xfce/brightness/icons/plus-5.png", tooltip);
		g_free(tooltip);
		gtk_box_pack_start(GTK_BOX(hbox), button, FALSE, FALSE, 0);
		gtk_size_group_add_widget(pd->groups[5], button);

		gtk_box_pack_start(GTK_BOX(pd->content), hbox, FALSE, FALSE, 0);

		g_ptr_array_add(pd->rows, row);
	}

	g_ptr_array_free(monitors, TRUE);

	if (!pd->popup_above)
		gtk_box_pack_start(GTK_BOX(pd->content), actions, FALSE, FALSE, 0);
}

/* -------------------------------------------------------------------------
 * Monitor synchronisation and periodic enforcement
 * ------------------------------------------------------------------------- */

/* Reconcile the monitor list with the stored brightness values.
 *
 * Newly detected monitors are always applied. When apply_all is TRUE (the
 * periodic guard) every known monitor is re-checked so gamma resets after
 * wake-up or login are repaired. The popup is rebuilt when the set of
 * monitors or the row order changes. */
static void sync_monitors(PluginData *pd, gboolean apply_all) {
	GPtrArray *monitors;
	GHashTable *known;
	gboolean changed = FALSE;
	gboolean popup_visible;
	guint i;

	monitors = detect_monitors();
	known = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	popup_visible = gtk_widget_get_visible(pd->popup);

	for (i = 0; i < monitors->len; i++) {
		MonitorInfo *mon = g_ptr_array_index(monitors, i);
		gpointer stored;
		gint value;
		gboolean is_new;

		g_hash_table_insert(known, g_strdup(mon->name), GINT_TO_POINTER(1));

		is_new = !g_hash_table_contains(pd->known_monitors, mon->name);

		if (is_new)
			changed = TRUE;

		/* New monitors always get their stored value; the periodic guard also
		 * re-checks every known monitor so gamma resets are repaired. */
		if (apply_all || is_new) {
			stored = g_hash_table_lookup(pd->persisted, mon->name);
			value = stored != NULL ? GPOINTER_TO_INT(stored) : 100;
			apply_brightness(mon->name, value);
		}
	}

	if (g_hash_table_size(known) != g_hash_table_size(pd->known_monitors))
		changed = TRUE;

	g_hash_table_destroy(pd->known_monitors);
	pd->known_monitors = known;

	g_ptr_array_free(monitors, TRUE);

	if (changed || pd->rows == NULL) {
		build_rows(pd, pd->persisted);

		if (popup_visible) {
			gtk_widget_show_all(pd->popup);
			position_popup(pd);
		}
	}
}

/* One-shot delayed monitor resync after a GDK monitor change signal. */
static gboolean sync_timeout_cb(gpointer data) {
	PluginData *pd = data;

	pd->sync_timeout = 0;
	sync_monitors(pd, TRUE);

	return G_SOURCE_REMOVE;
}

/* Debounce monitor-added/removed signals into a single delayed resync. */
static void schedule_sync(PluginData *pd) {
	if (pd->sync_timeout != 0)
		return;

	pd->sync_timeout = g_timeout_add(300, sync_timeout_cb, pd);
}

/* Periodic guard: reload config/state and enforce brightness.
 *
 * Runs once per second for the lifetime of the plugin. On X11 the gamma ramp
 * is compared before writing, so this is cheap when nothing was reset. */
static gboolean startup_sync_cb(gpointer data) {
	PluginData *pd = data;
	gboolean changed;

	load_config();
	changed = reload_shared(pd);

	if (changed && gtk_widget_get_visible(pd->popup)) {
		build_rows(pd, pd->persisted);
		gtk_widget_show_all(pd->popup);
		position_popup(pd);
	}

	sync_monitors(pd, TRUE);

	return G_SOURCE_CONTINUE;
}

/* GDK monitor-added/removed callback. */
static void on_display_monitor_changed(GdkDisplay *display, GdkMonitor *monitor, gpointer user_data) {
	(void)display;
	(void)monitor;

	schedule_sync(user_data);
}

/* -------------------------------------------------------------------------
 * Configuration, shared state and paths
 * ------------------------------------------------------------------------- */

/* Read brightness values from the old per-plugin XfceRc file.
 *
 * Used once to seed the shared state file after upgrading. */
static void load_legacy_persisted(PluginData *pd) {
	gchar *file;
	XfceRc *rc;
	gchar **groups;
	guint i;

	file = xfce_panel_plugin_lookup_rc_file(pd->plugin);

	if (file == NULL)
		return;

	rc = xfce_rc_simple_open(file, TRUE);
	g_free(file);

	if (rc == NULL)
		return;

	groups = xfce_rc_get_groups(rc);

	if (groups != NULL) {
		for (i = 0; groups[i] != NULL; i++) {
			if (xfce_rc_has_group(rc, groups[i])) {
				xfce_rc_set_group(rc, groups[i]);
				g_hash_table_insert(pd->persisted, g_strdup(groups[i]),
									GINT_TO_POINTER(xfce_rc_read_int_entry(rc, "brightness", 100)));
			}
		}

		g_strfreev(groups);
	}

	xfce_rc_close(rc);
}

/* Return the per-user config directory, creating it if needed. */
static gchar *app_config_dir(void) {
	gchar *dir;

	dir = g_build_filename(g_get_user_config_dir(), "xfce4", "brightness-applet", NULL);
	g_mkdir_with_parents(dir, 0700);

	return dir;
}

/* --------------------------- Wayland backend --------------------------- */

/* Check whether a pid exists (including zombies). */
static gboolean pid_is_running(GPid pid) {
	return pid > 0 && kill(pid, 0) == 0;
}

/* Verify that a pid belongs to wl-gammactl before signalling it. */
static gboolean pid_is_wl_gammactl(GPid pid) {
	gchar *path;
	gchar *contents = NULL;
	gboolean match;

	if (!pid_is_running(pid))
		return FALSE;

	path = g_strdup_printf("/proc/%d/comm", (gint)pid);
	match = (g_file_get_contents(path, &contents, NULL, NULL) && contents != NULL &&
			 g_str_has_prefix(contents, "wl-gammactl"));

	g_free(contents);
	g_free(path);

	return match;
}

/* Detect a Wayland session with wl-gammactl available. */
static gboolean detect_wayland_backend(void) {
	const gchar *session;
	const gchar *wayland_display;
	gchar *tool;
	gboolean wayland = FALSE;

	session = g_getenv("XDG_SESSION_TYPE");
	wayland_display = g_getenv("WAYLAND_DISPLAY");

	if ((session != NULL && g_ascii_strcasecmp(session, "wayland") == 0) ||
		(wayland_display != NULL && *wayland_display != '\0'))
		wayland = TRUE;

	if (!wayland)
		return FALSE;

	tool = g_find_program_in_path("wl-gammactl");

	if (tool == NULL)
		return FALSE;

	g_free(tool);
	return TRUE;
}

/* Set global Wayland brightness through one managed wl-gammactl process.
 *
 * wl-gammactl must stay connected for its gamma table to remain active, so a
 * new instance is started on changes and the old one is terminated. The pid
 * and last value in wayland-gamma.pid let all applets and the CLI share one
 * instance instead of spawning duplicates. */
static gboolean wayland_gamma_apply(gint value) {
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

	dir = app_config_dir();
	pid_path = g_build_filename(dir, "wayland-gamma.pid", NULL);

	if (g_file_get_contents(pid_path, &contents, NULL, NULL)) {
		gchar **parts = g_strsplit(contents, " ", 2);

		if (parts[0] != NULL && *parts[0] != '\0')
			old_pid = (GPid)g_ascii_strtoll(parts[0], NULL, 10);

		if (parts[1] != NULL && *parts[1] != '\0')
			old_value = (gint)g_ascii_strtoll(parts[1], NULL, 10);

		g_strfreev(parts);
		g_free(contents);
	}

	/* Reuse a live client only when it already represents this brightness. */
	if (pid_is_wl_gammactl(old_pid)) {
		if (old_value == value) {
			g_free(pid_path);
			g_free(dir);
			return TRUE;
		}

		/* Give the old client time to disconnect and release its gamma table
		 * before the replacement connects. */
		kill(old_pid, SIGTERM);

		for (i = 0; i < 50 && pid_is_running(old_pid); i++)
			g_usleep(10000);

		if (pid_is_running(old_pid))
			kill(old_pid, SIGKILL);
	}

	brightness = g_strdup_printf("%.3f", value / 100.0);

	argv[0] = "wl-gammactl";
	argv[1] = "-c";
	argv[2] = "1";
	argv[3] = "-b";
	argv[4] = brightness;
	argv[5] = "-g";
	argv[6] = "1";
	argv[7] = NULL;

	success =
		g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL,
					  NULL, NULL, &new_pid, &error);

	if (success) {
		/* Record pid+value so other applets and the CLI can reuse or replace
		 * this process instead of spawning duplicates. */
		gchar *line = g_strdup_printf("%d %d\n", (gint)new_pid, value);

		g_file_set_contents(pid_path, line, -1, NULL);
		g_free(line);
	} else {
		g_printerr("xfce4-brightness: failed to launch wl-gammactl: %s\n",
				   error != NULL ? error->message : "unknown error");
		g_clear_error(&error);
	}

	g_free(brightness);
	g_free(pid_path);
	g_free(dir);

	return success;
}

/* Path of the shared brightness state file. */
static gchar *state_file_path(void) {
	gchar *dir;
	gchar *path;

	dir = app_config_dir();
	path = g_build_filename(dir, "state.rc", NULL);
	g_free(dir);

	return path;
}

/* Path of the user configuration file. */
static gchar *config_file_path(void) {
	gchar *dir;
	gchar *path;

	dir = app_config_dir();
	path = g_build_filename(dir, "config.toml", NULL);
	g_free(dir);

	return path;
}

/* Convert a configured minimum percentage, rounding up to honour the limit. */
static gint config_min_to_percent(gdouble value) {
	gint rounded = (gint)value;

	if ((gdouble)rounded < value)
		rounded++;

	return CLAMP(rounded, 1, BRIGHTNESS_PERCENT_MAX);
}

/* Convert a configured maximum percentage, rounding down to honour the limit. */
static gint config_max_to_percent(gdouble value) {
	return CLAMP((gint)value, 1, BRIGHTNESS_PERCENT_MAX);
}

/* Return the config file mtime in microseconds, or 0 if it is missing. */
static gint64 config_file_mtime(const gchar *path) {
	GStatBuf st;

	if (g_stat(path, &st) != 0)
		return 0;

#if defined(__linux__)
	return (gint64)st.st_mtim.tv_sec * 1000000LL + (gint64)(st.st_mtim.tv_nsec / 1000);
#else
	return (gint64)st.st_mtime * 1000000LL;
#endif
}

/* Load config.toml.
 *
 * Top-level keys define minimum/maximum brightness and default increments.
 * Sections named after monitors override the increments and can set a
 * default_brightness used by Reset all. Values outside the accepted range are
 * ignored and produce a warning that is shown on the next user interaction.
 * The config file is only read here; creation is deferred to ensure_config(). */
static void load_config(void) {
	gchar *path;
	gchar *contents = NULL;
	gdouble min_value = MIN_BRIGHTNESS_DEFAULT;
	gdouble max_value = MAX_BRIGHTNESS_DEFAULT;
	gdouble invalid_min = 0.0;
	gdouble invalid_max = 0.0;
	gboolean min_invalid = FALSE;
	gboolean max_invalid = FALSE;
	gboolean modified = FALSE;
	gint64 mtime;
	GHashTable *increments;
	GHashTable *sections;
	gchar *section = NULL;
	gint default_small = 1;
	gint default_big = 5;

	path = config_file_path();

	mtime = config_file_mtime(path);

	/* Any config edit re-arms the warning dialog for the next user click. */
	if (!config_mtime_valid || mtime != config_mtime) {
		modified = TRUE;
		config_mtime = mtime;
		config_mtime_valid = TRUE;
		config_warning_shown = FALSE;
	}

	increments = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
	sections = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

	if (g_file_get_contents(path, &contents, NULL, NULL)) {
		gchar **lines = g_strsplit(contents, "\n", -1);
		guint i;

		for (i = 0; lines[i] != NULL; i++) {
			gchar *line = g_strstrip(lines[i]);
			gchar *comment;
			gchar *equals;
			gchar *key;
			gchar *value_string;
			gchar *close;
			gdouble parsed;
			gint increment;

			if (*line == '\0' || *line == '#')
				continue;

			comment = strchr(line, '#');

			if (comment != NULL)
				*comment = '\0';

			line = g_strstrip(line);

			if (*line == '\0')
				continue;

			/* TOML section header: subsequent keys belong to this monitor. */
			if (*line == '[') {
				close = strchr(line, ']');

				if (close != NULL) {
					gchar *name;

					*close = '\0';
					name = g_strstrip(line + 1);

					g_free(section);
					section = (*name != '\0') ? g_strdup(name) : NULL;

					if (section != NULL)
						g_hash_table_add(sections, g_strdup(section));
				}

				continue;
			}

			equals = strchr(line, '=');

			if (equals == NULL)
				continue;

			*equals = '\0';
			key = g_strstrip(line);
			value_string = g_strstrip(equals + 1);
			parsed = g_ascii_strtod(value_string, NULL);
			increment = (gint)parsed;

			/* Top-level keys configure global defaults; keys inside a section
			 * override values for that monitor. */
			if (section == NULL) {
				if (g_strcmp0(key, "min_brightness") == 0) {
					if (parsed > CONFIG_VALUE_MAX || parsed < CONFIG_VALUE_MIN) {
						min_invalid = TRUE;
						invalid_min = parsed;
					} else {
						min_value = parsed;
					}
				} else if (g_strcmp0(key, "max_brightness") == 0) {
					if (parsed > CONFIG_VALUE_MAX || parsed < CONFIG_VALUE_MIN) {
						max_invalid = TRUE;
						invalid_max = parsed;
					} else {
						max_value = parsed;
					}
				} else if (g_strcmp0(key, "small_increment") == 0) {
					if (increment > 0)
						default_small = increment;
				} else if (g_strcmp0(key, "big_increment") == 0) {
					if (increment > 0)
						default_big = increment;
				}
			} else {
				MonitorIncrements *inc;

				inc = g_hash_table_lookup(increments, section);

				if (inc == NULL) {
					inc = g_new0(MonitorIncrements, 1);
					inc->small_increment = default_small;
					inc->big_increment = default_big;
					inc->default_brightness = 100;
					g_hash_table_insert(increments, g_strdup(section), inc);
				}

				if (g_strcmp0(key, "small_increment") == 0) {
					if (increment > 0)
						inc->small_increment = increment;
				} else if (g_strcmp0(key, "big_increment") == 0) {
					if (increment > 0)
						inc->big_increment = increment;
				} else if (g_strcmp0(key, "default_brightness") == 0) {
					if (increment >= CONFIG_VALUE_MIN && increment <= CONFIG_VALUE_MAX)
						inc->default_brightness = increment;
				}
			}
		}

		g_strfreev(lines);
		g_free(contents);
	}

	g_free(section);

	if (monitor_increments != NULL)
		g_hash_table_destroy(monitor_increments);

	if (config_sections != NULL)
		g_hash_table_destroy(config_sections);

	monitor_increments = increments;
	config_sections = sections;
	default_small_increment = default_small;
	default_big_increment = default_big;

	min_brightness_percent = config_min_to_percent(min_value);
	max_brightness_percent = config_max_to_percent(max_value);

	if (wayland_backend) {
		if (min_brightness_percent > 100)
			min_brightness_percent = 100;

		if (max_brightness_percent > 100)
			max_brightness_percent = 100;
	}

	if (max_brightness_percent < min_brightness_percent)
		max_brightness_percent = min_brightness_percent;

	if (min_invalid || max_invalid) {
		GString *warning;

		warning = g_string_new("The following configuration values are "
							   "outside the allowed range and were ignored:\n");

		if (min_invalid)
			g_string_append_printf(warning, "\n  min_brightness = %g (must be between 5 and 1000)", invalid_min);

		if (max_invalid)
			g_string_append_printf(warning, "\n  max_brightness = %g (must be between 5 and 1000)", invalid_max);

		g_string_append(warning, "\n\nDefault values are used instead.");

		g_free(config_warning);
		config_warning = g_string_free(warning, FALSE);

		if (modified)
			config_warning_shown = FALSE;
	} else {
		g_clear_pointer(&config_warning, g_free);
		config_warning_shown = FALSE;
	}

	g_free(path);
}

/* Append commented-out sections for monitors that have none yet.
 *
 * The values stay commented so the root defaults apply until the user edits
 * them. This is only called from ensure_config(). */
static void ensure_monitor_sections(GPtrArray *monitors) {
	GString *append = NULL;
	gchar *path;
	gchar *old = NULL;
	gsize old_length = 0;
	GString *all;
	guint i;

	if (config_sections == NULL)
		return;

	for (i = 0; i < monitors->len; i++) {
		MonitorInfo *mon = g_ptr_array_index(monitors, i);
		MonitorIncrements *inc;

		if (g_hash_table_contains(config_sections, mon->name))
			continue;

		if (append == NULL)
			append = g_string_new(NULL);

		/* Values are written commented out so the root defaults apply until the
		 * user explicitly opts in to per-monitor overrides. */
		g_string_append_printf(append,
							   "\n[%s]\n"
							   "# small_increment = %d\n"
							   "# big_increment = %d\n"
							   "# default_brightness = 100\n",
							   mon->name, default_small_increment, default_big_increment);

		g_hash_table_add(config_sections, g_strdup(mon->name));

		inc = g_new0(MonitorIncrements, 1);
		inc->small_increment = default_small_increment;
		inc->big_increment = default_big_increment;
		inc->default_brightness = 100;
		g_hash_table_insert(monitor_increments, g_strdup(mon->name), inc);
	}

	if (append == NULL)
		return;

	path = config_file_path();
	all = g_string_new(NULL);

	if (g_file_get_contents(path, &old, &old_length, NULL)) {
		g_string_append_len(all, old, old_length);
		g_free(old);
	}

	g_string_append_len(all, append->str, append->len);
	g_file_set_contents(path, all->str, all->len, NULL);

	config_mtime = config_file_mtime(path);

	g_string_free(all, TRUE);
	g_string_free(append, TRUE);
	g_free(path);
}

/* Create config.toml and monitor sections on first user action. */
static void ensure_config(void) {
	gchar *path;
	GPtrArray *monitors;

	path = config_file_path();

	if (!g_file_test(path, G_FILE_TEST_EXISTS)) {
		g_file_set_contents(path,
							"min_brightness = 10\n"
							"max_brightness = 300\n"
							"small_increment = 1\n"
							"big_increment = 5\n",
							-1, NULL);
		config_mtime_valid = FALSE;
	}

	g_free(path);

	load_config();

	monitors = detect_monitors();
	ensure_monitor_sections(monitors);
	g_ptr_array_free(monitors, TRUE);
}

typedef struct {
	gchar *message;
	GtkWidget *button;
} ConfigWarning;

/* Idle callback that displays the pending config warning dialog. */
static gboolean show_config_warning_cb(gpointer data) {
	ConfigWarning *warning = data;
	GtkWidget *toplevel;
	GtkWidget *dialog;
	GtkWindow *parent = NULL;

	toplevel = gtk_widget_get_toplevel(warning->button);

	if (toplevel != NULL && GTK_IS_WINDOW(toplevel))
		parent = GTK_WINDOW(toplevel);

	dialog = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_WARNING,
									GTK_BUTTONS_OK, "%s", warning->message);
	gtk_window_set_title(GTK_WINDOW(dialog), "Brightness configuration");
	gtk_dialog_run(GTK_DIALOG(dialog));
	gtk_widget_destroy(dialog);

	g_object_unref(warning->button);
	g_free(warning->message);
	g_free(warning);

	return G_SOURCE_REMOVE;
}

/* Schedule the config warning dialog once for the current file version.
 *
 * Called from user actions; the idle callback avoids running a nested main
 * loop inside a button-press handler (which used to leave the applet stuck
 * in its pressed state). */
static void maybe_warn_config(PluginData *pd) {
	ConfigWarning *warning;

	load_config();

	if (config_warning == NULL || config_warning_shown)
		return;

	config_warning_shown = TRUE;

	warning = g_new0(ConfigWarning, 1);
	warning->message = g_strdup(config_warning);
	warning->button = g_object_ref(pd->button);

	g_idle_add(show_config_warning_cb, warning);
}

/* Reload the shared state file and report whether anything changed. */
static gboolean reload_shared(PluginData *pd) {
	GHashTable *fresh;
	GKeyFile *keyfile;
	gboolean changed = FALSE;

	fresh = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	keyfile = g_key_file_new();

	if (g_key_file_load_from_file(keyfile, pd->state_path, G_KEY_FILE_NONE, NULL)) {
		gsize n_groups = 0;
		gchar **groups = g_key_file_get_groups(keyfile, &n_groups);
		gsize i;

		for (i = 0; i < n_groups; i++) {
			if (g_key_file_has_key(keyfile, groups[i], "brightness", NULL)) {
				gint value = g_key_file_get_integer(keyfile, groups[i], "brightness", NULL);

				g_hash_table_insert(fresh, g_strdup(groups[i]), GINT_TO_POINTER(value));
			}
		}

		g_strfreev(groups);
	}

	g_key_file_free(keyfile);

	if (g_hash_table_size(fresh) != g_hash_table_size(pd->persisted)) {
		changed = TRUE;
	} else {
		GHashTableIter iter;
		gpointer key, value;

		g_hash_table_iter_init(&iter, fresh);

		while (g_hash_table_iter_next(&iter, &key, &value)) {
			gpointer old = g_hash_table_lookup(pd->persisted, key);

			if (old == NULL || GPOINTER_TO_INT(old) != GPOINTER_TO_INT(value)) {
				changed = TRUE;
				break;
			}
		}
	}

	if (changed) {
		g_hash_table_destroy(pd->persisted);
		pd->persisted = fresh;
	} else {
		g_hash_table_destroy(fresh);
	}

	return changed;
}

/* Atomically write the current monitor-to-brightness map. */
static void save_persisted(PluginData *pd) {
	GKeyFile *keyfile;
	GHashTableIter iter;
	gpointer key, value;
	gchar *data;
	gsize length;

	keyfile = g_key_file_new();
	g_hash_table_iter_init(&iter, pd->persisted);

	while (g_hash_table_iter_next(&iter, &key, &value)) {
		g_key_file_set_integer(keyfile, key, "brightness", GPOINTER_TO_INT(value));
	}

	data = g_key_file_to_data(keyfile, &length, NULL);
	g_file_set_contents(pd->state_path, data, length, NULL);
	g_free(data);
	g_key_file_free(keyfile);
}

/* -------------------------------------------------------------------------
 * Popup lifecycle and input handling
 * ------------------------------------------------------------------------- */

/* Release grabs, hide the popup and clear the applet toggle state. */
static void hide_popup(PluginData *pd) {
	if (!gtk_widget_get_visible(pd->popup))
		return;

	if (pd->seat_grabbed) {
		GdkSeat *seat = gdk_display_get_default_seat(gtk_widget_get_display(pd->popup));

		if (seat != NULL)
			gdk_seat_ungrab(seat);

		pd->seat_grabbed = FALSE;
	}

	if (pd->grabbed) {
		gtk_grab_remove(pd->popup);
		pd->grabbed = FALSE;
	}

	gtk_widget_hide(pd->popup);

	if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(pd->button))) {
		pd->syncing = TRUE;
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(pd->button), FALSE);
		pd->syncing = FALSE;
	}
}

/* Decide whether the popup needs to open above the applet.
 *
 * Uses the free space on the monitor containing the applet: open above when
 * the popup does not fit below and there is more room above. */
static gboolean popup_should_open_above(PluginData *pd, gint popup_height) {
	GdkWindow *window;
	GtkAllocation alloc;
	GdkDisplay *display;
	GdkMonitor *monitor;
	GdkRectangle geometry;
	XfceScreenPosition position;
	gint origin_x, origin_y;
	gint button_x, button_y, button_h;
	gint space_below, space_above;

	if (!gtk_widget_get_realized(pd->button))
		return FALSE;

	window = gtk_widget_get_window(pd->button);

	if (window == NULL)
		return FALSE;

	position = xfce_panel_plugin_get_screen_position(pd->plugin);

	if (!xfce_screen_position_is_horizontal(position))
		return FALSE;

	gdk_window_get_origin(window, &origin_x, &origin_y);
	gtk_widget_get_allocation(pd->button, &alloc);

	button_x = origin_x + alloc.x;
	button_y = origin_y + alloc.y;
	button_h = alloc.height;

	display = gtk_widget_get_display(pd->button);
	monitor = gdk_display_get_monitor_at_point(display, button_x, button_y);

	if (monitor == NULL)
		monitor = gdk_display_get_monitor(display, 0);

	if (monitor == NULL)
		return FALSE;

	gdk_monitor_get_geometry(monitor, &geometry);

	space_below = geometry.y + geometry.height - (button_y + button_h);
	space_above = button_y - geometry.y;

	return popup_height > space_below && space_above > space_below;
}

/* Place the popup next to the applet, clamped to the monitor geometry. */
static void position_popup(PluginData *pd) {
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

	if (!gtk_widget_get_realized(pd->button))
		return;

	window = gtk_widget_get_window(pd->button);

	if (window == NULL)
		return;

	gdk_window_get_origin(window, &origin_x, &origin_y);
	gtk_widget_get_allocation(pd->button, &alloc);

	button_x = origin_x + alloc.x;
	button_y = origin_y + alloc.y;
	button_w = alloc.width;
	button_h = alloc.height;

	gtk_widget_get_preferred_size(pd->popup, NULL, &req);

	display = gtk_widget_get_display(pd->button);
	monitor = gdk_display_get_monitor_at_point(display, button_x, button_y);

	if (monitor == NULL)
		monitor = gdk_display_get_monitor(display, 0);

	if (monitor != NULL)
		gdk_monitor_get_geometry(monitor, &geometry);
	else {
		geometry.x = 0;
		geometry.y = 0;
		geometry.width = 0;
		geometry.height = 0;
	}

	position = xfce_panel_plugin_get_screen_position(pd->plugin);

	if (xfce_screen_position_is_horizontal(position)) {
		x = button_x;
		y = pd->popup_above ? button_y - req.height : button_y + button_h;
	} else {
		y = button_y;

		if (xfce_screen_position_is_right(position))
			x = button_x - req.width;
		else
			x = button_x + button_w;
	}

	x = CLAMP(x, geometry.x, MAX(geometry.x, geometry.x + geometry.width - req.width));
	y = CLAMP(y, geometry.y, MAX(geometry.y, geometry.y + geometry.height - req.height));

	gtk_window_move(GTK_WINDOW(pd->popup), x, y);
}

/* Build fresh rows, choose placement, grab input and show the popup. */
static void show_popup(PluginData *pd) {
	GtkRequisition req;

	load_config();
	reload_shared(pd);
	sync_monitors(pd, FALSE);

	/* First pass uses normal ordering so the preferred height is known; if the
	 * popup must open above the applet, rebuild with the rows reversed. */
	pd->popup_above = FALSE;
	build_rows(pd, pd->persisted);
	gtk_widget_get_preferred_size(pd->popup, NULL, &req);

	if (popup_should_open_above(pd, req.height)) {
		pd->popup_above = TRUE;
		build_rows(pd, pd->persisted);
	}

	gtk_widget_show_all(pd->popup);
	position_popup(pd);

	{
		GdkWindow *popup_window = gtk_widget_get_window(pd->popup);
		GdkSeat *seat = gdk_display_get_default_seat(gtk_widget_get_display(pd->popup));
		GdkGrabStatus status = GDK_GRAB_FAILED;

		/* owner_events=TRUE lets clicks inside the popup reach its child buttons
		 * while clicks on other clients are reported to the popup for dismissal. */
		if (seat != NULL && popup_window != NULL)
			status = gdk_seat_grab(seat, popup_window, GDK_SEAT_CAPABILITY_ALL_POINTING, TRUE, NULL, NULL, NULL, NULL);

		if (status == GDK_GRAB_SUCCESS) {
			pd->seat_grabbed = TRUE;
		} else {
			gtk_grab_add(pd->popup);
			pd->grabbed = TRUE;
		}
	}

	gtk_widget_grab_focus(pd->popup);

	if (!gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(pd->button))) {
		pd->syncing = TRUE;
		gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(pd->button), TRUE);
		pd->syncing = FALSE;
	}
}

/* Applet button toggle handler. */
static void on_toggled(GtkToggleButton *button, gpointer user_data) {
	PluginData *pd = user_data;

	if (pd->syncing)
		return;

	maybe_warn_config(pd);

	if (gtk_toggle_button_get_active(button))
		show_popup(pd);
	else
		hide_popup(pd);
}

/* Close the popup when a click lands outside its screen rectangle. */
static gboolean on_popup_button_press(GtkWidget *widget, GdkEventButton *event, gpointer user_data) {
	PluginData *pd = user_data;
	GdkWindow *popup_window;
	GtkAllocation alloc;
	gint origin_x, origin_y;
	gboolean inside;

	popup_window = gtk_widget_get_window(widget);

	if (popup_window == NULL) {
		hide_popup(pd);
		return TRUE;
	}

	/* Use absolute coordinates: grabbed events may carry window-relative or
	 * redirected coordinates that are unreliable for hit-testing. */
	gdk_window_get_origin(popup_window, &origin_x, &origin_y);
	gtk_widget_get_allocation(widget, &alloc);

	inside = (event->x_root >= origin_x && event->x_root < origin_x + alloc.width && event->y_root >= origin_y &&
			  event->y_root < origin_y + alloc.height);

	if (!inside) {
		hide_popup(pd);
		return TRUE;
	}

	return FALSE;
}

/* Close an open popup when the applet itself is clicked. */
static gboolean on_applet_button_press(GtkWidget *widget, GdkEventButton *event, gpointer user_data) {
	PluginData *pd = user_data;

	(void)widget;

	if (event->button == 1) {
		maybe_warn_config(pd);

		if (gtk_widget_get_visible(pd->popup)) {
			hide_popup(pd);
			return TRUE;
		}
	}

	return FALSE;
}

/* Hide the popup if its input grab is broken. */
static gboolean on_popup_grab_broken(GtkWidget *widget, GdkEventGrabBroken *event, gpointer user_data) {
	PluginData *pd = user_data;

	(void)widget;
	(void)event;

	hide_popup(pd);

	return FALSE;
}

/* Close the popup on Escape. */
static gboolean on_popup_key_press(GtkWidget *widget, GdkEventKey *event, gpointer user_data) {
	PluginData *pd = user_data;

	(void)widget;

	if (event->keyval == GDK_KEY_Escape) {
		hide_popup(pd);
		return TRUE;
	}

	return FALSE;
}

/* Track panel icon-size changes for the applet icon. */
static gboolean on_size_changed(XfcePanelPlugin *plugin, gint size, gpointer user_data) {
	PluginData *pd = user_data;
	gint icon_size;
	GtkWidget *image;

	(void)size;

	icon_size = xfce_panel_plugin_get_icon_size(plugin);
	image = gtk_button_get_image(GTK_BUTTON(pd->button));

	if (image != NULL)
		gtk_image_set_pixel_size(GTK_IMAGE(image), icon_size);

	return TRUE;
}

/* -------------------------------------------------------------------------
 * Plugin lifecycle
 * ------------------------------------------------------------------------- */

/* Free all plugin data and child widgets. */
static void plugin_data_free(gpointer data) {
	PluginData *pd = data;
	guint i;

	if (pd->sync_timeout != 0)
		g_source_remove(pd->sync_timeout);

	if (pd->startup_timer != 0)
		g_source_remove(pd->startup_timer);

	if (pd->display != NULL)
		g_signal_handlers_disconnect_by_data(pd->display, pd);

	if (pd->popup != NULL)
		gtk_widget_destroy(pd->popup);

	if (pd->rows != NULL)
		g_ptr_array_free(pd->rows, TRUE);

	if (pd->persisted != NULL)
		g_hash_table_destroy(pd->persisted);

	if (pd->known_monitors != NULL)
		g_hash_table_destroy(pd->known_monitors);

	g_free(pd->state_path);

	for (i = 0; i < G_N_ELEMENTS(pd->groups); i++) {
		if (pd->groups[i] != NULL)
			g_object_unref(pd->groups[i]);
	}

	g_free(pd);
}

/* Panel destroy handler. */
static void on_plugin_destroy(XfcePanelPlugin *plugin, gpointer user_data) {
	PluginData *pd = user_data;

	(void)plugin;

	hide_popup(pd);
	g_object_set_data(G_OBJECT(pd->plugin), "brightness-plugin-data", NULL);
}

/* Panel save handler: state is already written on each change. */
static void on_plugin_save(XfcePanelPlugin *plugin, gpointer user_data) {
	PluginData *pd = user_data;

	(void)plugin;

	save_persisted(pd);
}

/* Construct the panel plugin widget, popup and signal handlers. */
static void brightness_construct(XfcePanelPlugin *plugin) {
	PluginData *pd;
	GtkWidget *image;
	GtkWidget *frame;
	guint i;

	xfce_panel_plugin_set_small(plugin, TRUE);
	xfce_panel_plugin_set_expand(plugin, FALSE);

	pd = g_new0(PluginData, 1);
	pd->plugin = plugin;
	pd->persisted = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

	for (i = 0; i < G_N_ELEMENTS(pd->groups); i++) {
		pd->groups[i] = gtk_size_group_new(GTK_SIZE_GROUP_BOTH);
	}

	pd->button = gtk_toggle_button_new();
	gtk_button_set_relief(GTK_BUTTON(pd->button), GTK_RELIEF_NONE);
	gtk_widget_set_focus_on_click(pd->button, FALSE);
	gtk_widget_set_tooltip_text(pd->button, "Monitor brightness");

	image = gtk_image_new_from_icon_name("display-brightness-symbolic", GTK_ICON_SIZE_BUTTON);
	gtk_button_set_image(GTK_BUTTON(pd->button), image);
	gtk_widget_show_all(pd->button);

	gtk_container_add(GTK_CONTAINER(plugin), pd->button);
	xfce_panel_plugin_add_action_widget(plugin, pd->button);

	pd->popup = gtk_window_new(GTK_WINDOW_POPUP);
	gtk_window_set_type_hint(GTK_WINDOW(pd->popup), GDK_WINDOW_TYPE_HINT_POPUP_MENU);
	gtk_window_set_decorated(GTK_WINDOW(pd->popup), FALSE);
	gtk_window_set_resizable(GTK_WINDOW(pd->popup), FALSE);
	gtk_window_set_skip_taskbar_hint(GTK_WINDOW(pd->popup), TRUE);
	gtk_window_set_skip_pager_hint(GTK_WINDOW(pd->popup), TRUE);
	gtk_window_set_keep_above(GTK_WINDOW(pd->popup), TRUE);
	gtk_window_set_accept_focus(GTK_WINDOW(pd->popup), TRUE);

	frame = gtk_frame_new(NULL);
	gtk_frame_set_shadow_type(GTK_FRAME(frame), GTK_SHADOW_OUT);
	gtk_container_add(GTK_CONTAINER(pd->popup), frame);

	pd->content = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
	gtk_container_set_border_width(GTK_CONTAINER(pd->content), 6);
	gtk_container_add(GTK_CONTAINER(frame), pd->content);

	pd->known_monitors = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
	pd->display = gtk_widget_get_display(GTK_WIDGET(plugin));
	/* Choose the backend before config/state values are clamped and applied. */
	wayland_backend = detect_wayland_backend();
	load_config();
	pd->state_path = state_file_path();

	/* Migrate the old per-plugin rc file once if no shared state exists yet. */
	if (!g_file_test(pd->state_path, G_FILE_TEST_EXISTS)) {
		load_legacy_persisted(pd);

		if (g_hash_table_size(pd->persisted) > 0)
			save_persisted(pd);
	}

	reload_shared(pd);
	sync_monitors(pd, TRUE);

	pd->startup_timer = g_timeout_add(1000, startup_sync_cb, pd);

	g_object_set_data_full(G_OBJECT(plugin), "brightness-plugin-data", pd, plugin_data_free);

	g_signal_connect(pd->button, "button-press-event", G_CALLBACK(on_applet_button_press), pd);
	g_signal_connect(pd->button, "toggled", G_CALLBACK(on_toggled), pd);
	g_signal_connect(pd->popup, "button-press-event", G_CALLBACK(on_popup_button_press), pd);
	g_signal_connect(pd->popup, "key-press-event", G_CALLBACK(on_popup_key_press), pd);
	g_signal_connect(pd->popup, "grab-broken-event", G_CALLBACK(on_popup_grab_broken), pd);
	g_signal_connect(pd->display, "monitor-added", G_CALLBACK(on_display_monitor_changed), pd);
	g_signal_connect(pd->display, "monitor-removed", G_CALLBACK(on_display_monitor_changed), pd);
	g_signal_connect(plugin, "size-changed", G_CALLBACK(on_size_changed), pd);
	g_signal_connect(plugin, "save", G_CALLBACK(on_plugin_save), pd);
	g_signal_connect(plugin, "destroy", G_CALLBACK(on_plugin_destroy), pd);

	gtk_widget_show(GTK_WIDGET(plugin));
}

XFCE_PANEL_PLUGIN_REGISTER(brightness_construct);
