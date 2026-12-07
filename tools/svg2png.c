#include <gdk-pixbuf/gdk-pixbuf.h>
#include <stdio.h>
#include <stdlib.h>

int
main (int argc, char **argv)
{
  GError *error = NULL;
  GdkPixbuf *pixbuf;
  gint size;

  if (argc != 4)
    {
      fprintf (stderr, "usage: %s INPUT.svg OUTPUT.png SIZE\n", argv[0]);
      return 1;
    }

  size = atoi (argv[3]);

  if (size <= 0)
    {
      fprintf (stderr, "invalid size: %s\n", argv[3]);
      return 1;
    }

  pixbuf = gdk_pixbuf_new_from_file_at_scale (argv[1], size, size, TRUE, &error);

  if (pixbuf == NULL)
    {
      fprintf (stderr, "failed to load %s: %s\n", argv[1], error->message);
      g_error_free (error);
      return 1;
    }

  if (!gdk_pixbuf_save (pixbuf, argv[2], "png", &error, NULL))
    {
      fprintf (stderr, "failed to save %s: %s\n", argv[2], error->message);
      g_error_free (error);
      g_object_unref (pixbuf);
      return 1;
    }

  g_object_unref (pixbuf);
  return 0;
}
