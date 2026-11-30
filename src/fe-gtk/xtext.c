/* X-Chat
 * Copyright (C) 1998 Peter Zelezny.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin St, Fifth Floor, Boston, MA 02110-1301, USA
 * =========================================================================
 *
 * xtext, the text widget used by X-Chat.
 * By Peter Zelezny <zed@xchat.org>.
 *
 */

#define GDK_MULTIHEAD_SAFE
#define MARGIN 2						/* dont touch. */
#define REFRESH_TIMEOUT 20
#define WORDWRAP_LIMIT 24

#include <string.h>
#include <ctype.h>
#include <stdlib.h>
#include <time.h>

#include "config.h"
#include "../common/fabulor.h"
#include "../common/fe.h"
#include "../common/util.h"
#include "../common/fabulorc.h"
#include "../common/url.h"

#ifdef WIN32
#include "marshal.h"
#else
#include "../common/marshal.h"
#endif

#include "fe-gtk.h"
#include "gtk-compat.h"
#include "xtext.h"
#include "display-name.h"
#include "xtext-geometry.h"
#include "xtext-performance.h"
#include "xtext-scroll-copy.h"
#include "xtext-selection.h"
#include "xtext-widget-class.h"
#include "ui-performance-profile.h"
#include "fkeys.h"
#include "theme/theme-access.h"

#define charlen(str) g_utf8_skip[*(guchar *)(str)]

#ifdef WIN32
#include <io.h>
#include <glib/gwin32.h>
#else
#include <unistd.h>
#endif
#include <gdk/gdkcairo.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <pango/pangocairo.h>

/* is delimiter */
#define is_del(c) \
	(c == ' ' || c == '\n' || c == '>' || c == '<' || c == 0)

/* force scrolling off */
#define dontscroll(buf) (buf)->last_pixel_pos = 0x7fffffff

typedef struct
{
	int nick_start;
	int ellipsis;
	int original_end;
	int original_length;
	int limit;
	unsigned char original[];
} XTextNickname;

enum { XTEXT_NAME_ELLIPSIS_LEN = sizeof (FABULOR_NAME_ELLIPSIS) - 1 };

struct textentry
{
	struct textentry *next;
	struct textentry *prev;
	unsigned char *str;
	time_t stamp;
	gint16 str_width;
	gint16 str_len;
	gint16 mark_start;
	gint16 mark_end;
	gint16 indent;
	gint16 left_len;
	GSList *slp;
	GSList *sublines;
	int subline_count;
	guchar tag;
	guchar pad1;
	guchar pad2;
	GList *marks;	/* List of found strings */
	XTextNickname *nickname;
};

static unsigned char *
xtext_entry_original (textentry *ent)
{
	return ent->nickname ? ent->nickname->original : ent->str;
}

static int
xtext_entry_original_length (textentry *ent)
{
	return ent->nickname ? ent->nickname->original_length : ent->str_len;
}

static int
xtext_offset_to_original (textentry *ent, int offset)
{
	XTextNickname *nick = ent->nickname;

	if (!nick || offset <= nick->ellipsis)
		return offset;
	return nick->original_end + MAX (0, offset - nick->ellipsis - XTEXT_NAME_ELLIPSIS_LEN);
}

static int
xtext_offset_to_display (textentry *ent, int offset, gboolean end)
{
	XTextNickname *nick = ent->nickname;

	if (!nick || offset <= nick->ellipsis)
		return offset;
	if (offset < nick->original_end)
		return nick->ellipsis + (end ? XTEXT_NAME_ELLIPSIS_LEN : 0);
	return nick->ellipsis + XTEXT_NAME_ELLIPSIS_LEN + offset - nick->original_end;
}

static gboolean
xtext_hit_shortened_nickname (textentry *ent, int offset)
{
	return ent->nickname && offset >= ent->nickname->nick_start &&
		offset < ent->nickname->ellipsis + XTEXT_NAME_ELLIPSIS_LEN;
}

enum
{
	WORD_CLICK,
	SET_SCROLL_ADJUSTMENTS,
	LAST_SIGNAL
};

enum
{
	PROP_0,
	PROP_HADJUSTMENT,
	PROP_VADJUSTMENT,
	PROP_HSCROLL_POLICY,
	PROP_VSCROLL_POLICY
};


static guint xtext_signals[LAST_SIGNAL];

G_DEFINE_TYPE_WITH_CODE (GtkXText, gtk_xtext, GTK_TYPE_WIDGET,
	G_IMPLEMENT_INTERFACE (GTK_TYPE_SCROLLABLE, NULL)
	G_IMPLEMENT_INTERFACE (GTK_TYPE_ACCESSIBLE_TEXT,
		fabulor_xtext_accessible_text_interface_init))

char *nocasestrstr (const char *text, const char *tofind);	/* util.c */
int xtext_get_stamp_str (time_t, char **);
static void gtk_xtext_render_page (GtkXText * xtext);
static void gtk_xtext_calc_lines (xtext_buffer *buf, int);
static gboolean gtk_xtext_is_selecting (GtkXText *xtext);
static char *gtk_xtext_selection_get_text (GtkXText *xtext, int *len_ret);
static gchar *gtk_xtext_selection_text (GtkWidget *widget, gint *length,
	gpointer user_data);
static void gtk_xtext_selection_lost (GtkWidget *widget, gpointer user_data);
static void gtk_xtext_unselect (GtkXText *xtext);
static textentry *gtk_xtext_nth (GtkXText *xtext, int line, int *subline);
static void gtk_xtext_adjustment_changed (GtkAdjustment * adj,
												GtkXText * xtext);
static void gtk_xtext_scroll_adjustments (GtkXText *xtext, GtkAdjustment *hadj,
										GtkAdjustment *vadj);
static void gtk_xtext_set_property (GObject *object, guint prop_id,
										const GValue *value, GParamSpec *pspec);
static void gtk_xtext_get_property (GObject *object, guint prop_id,
										GValue *value, GParamSpec *pspec);
static int gtk_xtext_render_ents (GtkXText * xtext, textentry *, textentry *);
static void gtk_xtext_recalc_widths (xtext_buffer *buf, int);
static void gtk_xtext_fix_indent (xtext_buffer *buf);
static int gtk_xtext_find_subline (GtkXText *xtext, textentry *ent, int line);
/* static char *gtk_xtext_conv_color (unsigned char *text, int len, int *newlen); */
static unsigned char *
gtk_xtext_strip_color (unsigned char *text, int len, unsigned char *outbuf,
							  int *newlen, GSList **slp, int strip_hidden);
static unsigned char *
xtext_full_nickname (textentry *ent, unsigned char *buffer)
{
	XTextNickname *nick = ent->nickname;

	return gtk_xtext_strip_color (nick->original + nick->nick_start,
		nick->original_end - nick->nick_start, buffer, NULL, NULL, TRUE);
}
static gboolean gtk_xtext_check_ent_visibility (GtkXText * xtext, textentry *find_ent, int add);
static int gtk_xtext_render_page_timeout (GtkXText * xtext);
static GList * gtk_xtext_search_textentry (xtext_buffer *, textentry *);
static void gtk_xtext_search_textentry_add (xtext_buffer *, textentry *, GList *, gboolean);
static void gtk_xtext_search_textentry_del (xtext_buffer *, textentry *);
static void gtk_xtext_search_textentry_fini (gpointer, gpointer);
static void gtk_xtext_search_fini (xtext_buffer *);
static gboolean gtk_xtext_search_init (xtext_buffer *buf, const gchar *text, gtk_xtext_search_flags flags, GError **perr);
static char * gtk_xtext_get_word (GtkXText * xtext, int x, int y, textentry ** ret_ent, int *ret_off, int *ret_len, GSList **slp);
static void gtk_xtext_get_hit (GtkXText *xtext, int x, int y,
	FabulorXTextHit *hit);
static gboolean gtk_xtext_word_select_char (const unsigned char *ch);
static gboolean gtk_xtext_get_word_select_range (GtkXText *xtext, int x, int y, textentry **ret_ent, int *ret_off, int *ret_len);
static void gtk_xtext_set_pointer_cursor (GtkXText *xtext,
	const gchar *name);
static void gtk_xtext_pointer_motion (GtkWidget *widget, gdouble x,
	gdouble y, GdkModifierType state, gpointer user_data);
static void gtk_xtext_pointer_leave (GtkWidget *widget, gpointer user_data);
static gboolean gtk_xtext_button_press (GtkWidget *widget, guint button,
	guint n_press, gdouble x, gdouble y, GdkModifierType state,
	gpointer user_data);
static gboolean gtk_xtext_button_release (GtkWidget *widget, guint button,
	gdouble x, gdouble y, GdkModifierType state, gpointer user_data);
static gboolean gtk_xtext_drag_begin (GtkWidget *widget, gdouble x,
	gdouble y, GdkModifierType state, gpointer user_data);
static void gtk_xtext_drag_update (GtkWidget *widget, gdouble x, gdouble y,
	GdkModifierType state, gpointer user_data);
static void gtk_xtext_drag_end (GtkWidget *widget, gdouble x, gdouble y,
	GdkModifierType state, gpointer user_data);
static gboolean gtk_xtext_scroll (GtkWidget *widget, gdouble dx,
	gdouble dy, gpointer user_data);
static void gtk_xtext_focus_changed (GtkWidget *widget, gpointer user_data);
static void gtk_xtext_accessible_schedule (GtkXText *xtext);
static int gtk_xtext_text_width (GtkXText *xtext, unsigned char *text, int len);

typedef struct
{
	int left;
	int right;
	int visible_width;
	int visible_bytes;
	int ellipsis_width;
} XTextPrefix;

static gboolean gtk_xtext_prefix_geometry (GtkXText *xtext,
	textentry *ent, XTextPrefix *prefix);
static gboolean gtk_xtext_query_tooltip (GtkWidget *widget, gint x, gint y,
	gboolean keyboard, GtkTooltip *tooltip, gpointer data);


static gchar *
gtk_xtext_accessible_build (GtkXText *xtext)
{
	GString *snapshot = g_string_sized_new (4096);
	textentry *ent;
	textentry *first = NULL;
	gsize estimated_bytes = 0;
	gboolean first_line = TRUE;

	if (!xtext->buffer)
		return g_string_free (snapshot, FALSE);
	for (ent = xtext->buffer->text_last; ent; ent = ent->prev)
	{
		gsize entry_bytes = (gsize) xtext_entry_original_length (ent) + 129;

		if (first && estimated_bytes + entry_bytes >
			FABULOR_XTEXT_ACCESSIBLE_MAX_BYTES)
			break;
		first = ent;
		estimated_bytes += entry_bytes;
	}
	for (ent = first; ent; ent = ent->next)
	{
		gchar *stripped;
		gint stripped_length = 0;

		if (!first_line)
			g_string_append_c (snapshot, '\n');
		first_line = FALSE;
		if (xtext->buffer->time_stamp)
		{
			gchar *stamp = NULL;
			gint stamp_length = xtext_get_stamp_str (ent->stamp, &stamp);

			if (stamp_length > 0)
				g_string_append_len (snapshot, stamp, stamp_length);
			g_free (stamp);
		}
		stripped = (gchar *) gtk_xtext_strip_color (xtext_entry_original (ent),
			xtext_entry_original_length (ent), NULL, &stripped_length, NULL, TRUE);
		g_string_append_len (snapshot, stripped, stripped_length);
		g_free (stripped);
	}
	return g_string_free (snapshot, FALSE);
}

static void
gtk_xtext_accessible_refresh (FabulorXTextAccessible *accessible,
	gpointer user_data)
{
	GtkXText *xtext = GTK_XTEXT (user_data);
	FabulorXTextAccessibleChange change;
	gchar *snapshot;
	gint64 started = 0;
	gint64 built = 0;

	if (!xtext->accessible_dirty)
		return;
	if (fabulor_ui_profile_enabled ())
		started = g_get_monotonic_time ();
	xtext->accessible_dirty = FALSE;
	snapshot = gtk_xtext_accessible_build (xtext);
	if (started)
		built = g_get_monotonic_time ();
	if (fabulor_xtext_accessible_replace (accessible, snapshot, &change))
		fabulor_xtext_accessible_notify (GTK_WIDGET (xtext), &change);
	if (started)
		fabulor_ui_profile_log ("accessible",
			"total_us=%" G_GINT64_FORMAT " build_us=%" G_GINT64_FORMAT
			" bytes=%" G_GSIZE_FORMAT,
			g_get_monotonic_time () - started, built - started,
			strlen (snapshot));
	g_free (snapshot);
}

static gboolean
gtk_xtext_accessible_update (gpointer user_data)
{
	GtkXText *xtext = GTK_XTEXT (user_data);

	xtext->accessible_update_tag = 0;
	gtk_xtext_accessible_refresh (xtext->accessible_text, xtext);
	return G_SOURCE_REMOVE;
}

static void
gtk_xtext_accessible_schedule (GtkXText *xtext)
{
	if (!xtext->accessible_text)
		return;
	xtext->accessible_dirty = TRUE;
	if (fabulor_xtext_accessible_is_observed (xtext->accessible_text) &&
		!xtext->accessible_update_tag)
		xtext->accessible_update_tag = g_idle_add (gtk_xtext_accessible_update,
			xtext);
}


static inline void
gtk_xtext_cursor_unref (GdkCursor *cursor)
{
	if (!cursor)
		return;
	g_object_unref (cursor);
}

static inline void
xtext_set_source_color (cairo_t *cr, const XTextColor *color, gdouble alpha)
{
	cairo_set_source_rgba (cr, color->red, color->green,
		color->blue, color->alpha * alpha);
}

static inline gdouble
xtext_adj_get_value (GtkAdjustment *adj)
{
	return gtk_adjustment_get_value (adj);
}

static inline void
xtext_adj_set_value (GtkAdjustment *adj, gdouble value)
{
	gtk_adjustment_set_value (adj, value);
}

static inline gdouble
xtext_adj_get_upper (GtkAdjustment *adj)
{
	return gtk_adjustment_get_upper (adj);
}

static inline void
xtext_adj_set_upper (GtkAdjustment *adj, gdouble upper)
{
	gtk_adjustment_set_upper (adj, upper);
}

static inline gdouble
xtext_adj_get_lower (GtkAdjustment *adj)
{
	return gtk_adjustment_get_lower (adj);
}

static inline void
xtext_adj_set_lower (GtkAdjustment *adj, gdouble lower)
{
	gtk_adjustment_set_lower (adj, lower);
}

static inline gdouble
xtext_adj_get_page_size (GtkAdjustment *adj)
{
	return gtk_adjustment_get_page_size (adj);
}

static inline void
xtext_adj_set_page_size (GtkAdjustment *adj, gdouble page_size)
{
	gtk_adjustment_set_page_size (adj, page_size);
}

static inline gdouble
xtext_adj_get_page_increment (GtkAdjustment *adj)
{
	return gtk_adjustment_get_page_increment (adj);
}

static void
xtext_adjustment_apply (GtkAdjustment *adj, gdouble lower, gdouble upper, gdouble value, gdouble page_size)
{
	gtk_adjustment_set_lower (adj, lower);
	gtk_adjustment_set_upper (adj, upper);
	gtk_adjustment_set_page_size (adj, page_size);
	gtk_adjustment_set_value (adj, value);
}

static inline void
xtext_adj_set_page_increment (GtkAdjustment *adj, gdouble page_increment)
{
	gtk_adjustment_set_page_increment (adj, page_increment);
}


static gboolean
xtext_begin_draw (GtkXText *xtext, cairo_t **context)
{
	g_return_val_if_fail (context != NULL, FALSE);
	*context = fabulor_xtext_render_target_create_context (
		xtext->render_target);
	if (*context)
		return TRUE;
	if (gtk_widget_get_realized (GTK_WIDGET (xtext)))
		gtk_widget_queue_draw (GTK_WIDGET (xtext));
	return FALSE;
}

static inline void
xtext_draw_rectangle (GtkXText *xtext, cairo_t *cr, const XTextColor *color, int x, int y, int width, int height)
{
	cairo_save (cr);

	xtext_set_source_color (cr, color, 1.0);
	cairo_set_operator (cr, CAIRO_OPERATOR_SOURCE);
	cairo_rectangle (cr, (double)x, (double)y, (double)width, (double)height);
	cairo_fill (cr);

	cairo_restore (cr);
}

static inline void
xtext_draw_line (GtkXText *xtext, cairo_t *cr, const XTextColor *color, int x1, int y1, int x2, int y2)
{
	cairo_save (cr);
	if (xtext->prefix_clip)
	{
		cairo_rectangle (cr, xtext->prefix_clip_left, MIN (y1, y2) - 2,
			xtext->prefix_clip_width, abs (y2 - y1) + 5);
		cairo_clip (cr);
	}

	/* Disable antialiasing for crispy 1-pixel lines */
	cairo_set_antialias (cr, CAIRO_ANTIALIAS_NONE);
	xtext_set_source_color (cr, color, 1.0);
	cairo_set_line_cap (cr, CAIRO_LINE_CAP_SQUARE);
	cairo_set_operator (cr, CAIRO_OPERATOR_SOURCE);
	cairo_set_line_width (cr, 1.0);
	cairo_move_to (cr, x1, y1);
	cairo_line_to (cr, x2, y2);
	cairo_stroke (cr);

	cairo_restore (cr);
}

static void
xtext_draw_bg_offset (GtkXText *xtext, int x, int y, int width, int height, int tile_x, int tile_y)
{
	cairo_t *cr;
	FabulorXTextGeometry geometry;

	if (!xtext_begin_draw (xtext, &cr))
		return;
	if (fabulor_xtext_geometry_from_widget (GTK_WIDGET (xtext), &geometry))
		/* Message colours can remain active when a wrapped line starts the
		 * frame. Image dimming must always use the transcript background. */
		fabulor_xtext_background_paint (xtext->background, cr, &xtext->palette[XTEXT_BG],
			&geometry, x, y, width, height, tile_x, tile_y,
			prefs.hex_text_background_dim);

	cairo_destroy (cr);
}

static inline void
xtext_draw_bg (GtkXText *xtext, int x, int y, int width, int height)
{
	xtext_draw_bg_offset (xtext, x, y, width, height, xtext->ts_x, xtext->ts_y);
}

/* ======================================= */
/* ============ PANGO BACKEND ============ */
/* ======================================= */

#define EMPH_ITAL 1
#define EMPH_BOLD 2
#define EMPH_HIDDEN 4
static PangoAttrList *attr_lists[4];
static int fontwidths[4][128];
static GHashTable *xtext_flag_pixbuf_cache;

static gboolean
xtext_emoji_flag_code_at (const char *str, int len, char code[3], int *bytes)
{
	gunichar first;
	gunichar second;
	const char *next;
	int first_len;
	int second_len;

	if (len < 8 || str == NULL)
		return FALSE;

	first = g_utf8_get_char_validated (str, len);
	if (first < 0x1F1E6 || first > 0x1F1FF)
		return FALSE;

	next = g_utf8_next_char (str);
	first_len = next - str;
	if (first_len >= len)
		return FALSE;

	second = g_utf8_get_char_validated (next, len - first_len);
	if (second < 0x1F1E6 || second > 0x1F1FF)
		return FALSE;

	second_len = g_utf8_next_char (next) - next;
	code[0] = (char) ('a' + (first - 0x1F1E6));
	code[1] = (char) ('a' + (second - 0x1F1E6));
	code[2] = '\0';
	*bytes = first_len + second_len;

	return TRUE;
}

static GdkPixbuf *
xtext_emoji_flag_load_pixbuf (GtkXText *xtext, const char *code)
{
	GdkPixbuf *pixbuf = NULL;
	GError *error = NULL;
	char *name;
	char *path;
	int device_height;
	int device_width;
	int scale_factor = fabulor_xtext_scale_factor (
		gtk_widget_get_scale_factor (GTK_WIDGET (xtext)));

	if (!fabulor_xtext_inline_image_size (xtext->fontsize, scale_factor,
		NULL, NULL, &device_width, &device_height))
		return NULL;
	name = g_strdup_printf ("%s.png", code);

#ifdef G_OS_WIN32
	{
		char *base_path = g_win32_get_package_installation_directory_of_module (NULL);
		if (base_path)
		{
			path = g_build_filename (base_path, "share", "emoji-flags", name, NULL);
			pixbuf = gdk_pixbuf_new_from_file_at_scale (path, device_width,
				device_height, TRUE, &error);
			g_clear_error (&error);
			g_free (path);
			g_free (base_path);
		}
	}
#endif

	if (!pixbuf)
	{
		path = g_build_filename ("share", "emoji-flags", name, NULL);
		pixbuf = gdk_pixbuf_new_from_file_at_scale (path, device_width,
			device_height, TRUE, &error);
		g_clear_error (&error);
		g_free (path);
	}

	g_free (name);
	return pixbuf;
}

static GdkPixbuf *
xtext_emoji_flag_get_pixbuf (GtkXText *xtext, const char *code)
{
	GdkPixbuf *pixbuf;
	char *key;
	int logical_height;
	int scale_factor = fabulor_xtext_scale_factor (
		gtk_widget_get_scale_factor (GTK_WIDGET (xtext)));

	if (xtext_flag_pixbuf_cache == NULL)
		xtext_flag_pixbuf_cache = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_object_unref);

	if (!fabulor_xtext_inline_image_size (xtext->fontsize, scale_factor,
		NULL, &logical_height, NULL, NULL))
		return NULL;
	key = g_strdup_printf ("%s:%d:%d", code, logical_height, scale_factor);
	pixbuf = g_hash_table_lookup (xtext_flag_pixbuf_cache, key);
	if (pixbuf)
	{
		g_free (key);
		return pixbuf;
	}

	pixbuf = xtext_emoji_flag_load_pixbuf (xtext, code);
	if (!pixbuf)
	{
		g_free (key);
		return NULL;
	}

	g_hash_table_insert (xtext_flag_pixbuf_cache, key, pixbuf);
	return pixbuf;
}

static gboolean
xtext_emoji_flag_at (GtkXText *xtext, const char *str, int len, int *bytes, GdkPixbuf **pixbuf)
{
	char code[3];

	if (!xtext_emoji_flag_code_at (str, len, code, bytes))
		return FALSE;

	*pixbuf = xtext_emoji_flag_get_pixbuf (xtext, code);
	return *pixbuf != NULL;
}

static int
xtext_emoji_flag_width (GtkXText *xtext, GdkPixbuf *pixbuf)
{
	int logical_width;
	int scale_factor = fabulor_xtext_scale_factor (
		gtk_widget_get_scale_factor (GTK_WIDGET (xtext)));

	if (!fabulor_xtext_device_to_logical (gdk_pixbuf_get_width (pixbuf),
		scale_factor, &logical_width))
		return 0;
	return logical_width + 2;
}

static PangoAttribute *
xtext_pango_attr (PangoAttribute *attr)
{
	attr->start_index = PANGO_ATTR_INDEX_FROM_TEXT_BEGINNING;
	attr->end_index = PANGO_ATTR_INDEX_TO_TEXT_END;
	return attr;
}

static void
xtext_pango_init (GtkXText *xtext)
{
	size_t i;
	int j;
	char buf[2] = "\000";

	if (attr_lists[0])
	{
		for (i = 0; i < (EMPH_ITAL | EMPH_BOLD); i++)
			pango_attr_list_unref (attr_lists[i]);
	}

	for (i = 0; i < sizeof attr_lists / sizeof attr_lists[0]; i++)
	{
		attr_lists[i] = pango_attr_list_new ();
		switch (i)
		{
		case 0:		/* Roman */
			break;
		case EMPH_ITAL:		/* Italic */
			pango_attr_list_insert (attr_lists[i],
				xtext_pango_attr (pango_attr_style_new (PANGO_STYLE_ITALIC)));
			break;
		case EMPH_BOLD:		/* Bold */
			pango_attr_list_insert (attr_lists[i],
				xtext_pango_attr (pango_attr_weight_new (PANGO_WEIGHT_BOLD)));
			break;
		case EMPH_ITAL | EMPH_BOLD:		/* Italic Bold */
			pango_attr_list_insert (attr_lists[i],
				xtext_pango_attr (pango_attr_style_new (PANGO_STYLE_ITALIC)));
			pango_attr_list_insert (attr_lists[i],
				xtext_pango_attr (pango_attr_weight_new (PANGO_WEIGHT_BOLD)));
			break;
		}

		/* Now initialize fontwidths[i] */
		pango_layout_set_attributes (xtext->layout, attr_lists[i]);
		for (j = 0; j < 128; j++)
		{
			buf[0] = j;
			pango_layout_set_text (xtext->layout, buf, 1);
			pango_layout_get_pixel_size (xtext->layout, &fontwidths[i][j], NULL);
		}
	}
	xtext->space_width = fontwidths[0][' '];
}

static void
backend_font_close (GtkXText *xtext)
{
	pango_font_description_free (xtext->font->font);
}

static void
backend_init (GtkXText *xtext)
{
	if (xtext->layout == NULL)
	{
		xtext->layout = gtk_widget_create_pango_layout (GTK_WIDGET (xtext), 0); 
		if (xtext->font)
			pango_layout_set_font_description (xtext->layout, xtext->font->font);
	}
}

static void
backend_deinit (GtkXText *xtext)
{
	if (xtext->layout)
	{
		g_object_unref (xtext->layout);
		xtext->layout = NULL;
	}
}

static PangoFontDescription *
backend_font_open_real (char *name)
{
	PangoFontDescription *font;

	font = pango_font_description_from_string (name);
	if (font && pango_font_description_get_size (font) == 0)
	{
		pango_font_description_free (font);
		font = pango_font_description_from_string ("sans 11");
	}
	if (!font)
		font = pango_font_description_from_string ("sans 11");

	return font;
}

static void
backend_font_open (GtkXText *xtext, char *name)
{
	PangoLanguage *lang;
	PangoContext *context;
	PangoFontMetrics *metrics;
	FabulorXTextFontMetrics logical_metrics;
	gint pango_height = -1;

	xtext->font = &xtext->pango_font;
	xtext->font->font = backend_font_open_real (name);
	if (!xtext->font->font)
	{
		xtext->font = NULL;
		return;
	}

	backend_init (xtext);
	pango_layout_set_font_description (xtext->layout, xtext->font->font);
	xtext_pango_init (xtext);

	/* vte does it this way */
	context = gtk_widget_get_pango_context (GTK_WIDGET (xtext));
	lang = pango_context_get_language (context);
	metrics = pango_context_get_metrics (context, xtext->font->font, lang);
	/*
	 * In later versions of pango, a font's height should be calculated like
	 * this to account for line gap; a typical symptom of not doing so is
	 * cutting off the underscore on some fonts.
	 */
#if PANGO_VERSION_CHECK(1, 44, 0)
	pango_height = pango_font_metrics_get_height (metrics);
#endif
	if (fabulor_xtext_font_metrics_init (
		pango_font_metrics_get_ascent (metrics),
		pango_font_metrics_get_descent (metrics), pango_height, PANGO_SCALE,
		FALSE, &logical_metrics))
	{
		xtext->font->ascent = logical_metrics.ascent;
		xtext->font->descent = logical_metrics.descent;
		xtext->fontsize = logical_metrics.line_height;
	}

	pango_font_metrics_unref (metrics);
}

static int
backend_get_text_width_emph (GtkXText *xtext, guchar *str, int len, int emphasis)
{
	int width;
	guchar *segment;
	int segment_len;

	if (len <= 0 || *str == 0)
		return 0;

	if ((emphasis & EMPH_HIDDEN))
		return 0;
	emphasis &= (EMPH_ITAL | EMPH_BOLD);
	if (len == 1 && *str < 128)
		return fontwidths[emphasis][*str];

	width = 0;
	segment = str;
	segment_len = 0;
	pango_layout_set_attributes (xtext->layout, attr_lists[emphasis]);
	while (len > 0)
	{
		GdkPixbuf *pixbuf;
		int flag_len;
		int mbl;

		if (xtext_emoji_flag_at (xtext, (const char *) str, len, &flag_len, &pixbuf))
		{
			width += fabulor_xtext_layout_text_width (xtext->layout,
				(const gchar *) segment, segment_len);
			width += xtext_emoji_flag_width (xtext, pixbuf);
			str += flag_len;
			len -= flag_len;
			segment = str;
			segment_len = 0;
			continue;
		}

		mbl = charlen(str);
		if (mbl > len)
			break;
		str += mbl;
		len -= mbl;
		segment_len += mbl;
	}

	width += fabulor_xtext_layout_text_width (xtext->layout,
		(const gchar *) segment, segment_len);
	return width;
}

static int
backend_get_text_width_slp (GtkXText *xtext, guchar *str, GSList *slp)
{
	int width = 0;

	while (slp)
	{
		offlen_t *meta;

		meta = slp->data;
		width += backend_get_text_width_emph (xtext, str, meta->len, meta->emph);
		str += meta->len;
		slp = g_slist_next (slp);
	}

	return width;
}

static void
backend_draw_text_emph (GtkXText *xtext, gboolean dofill, int x, int y,
						 char *str, int len, int str_width, int emphasis)
{
	cairo_t *cr;
	char *segment;
	char *p;
	int segment_len;
	int remaining;
	int draw_x;

	if (!xtext_begin_draw (xtext, &cr))
		return;

	pango_layout_set_attributes (xtext->layout, attr_lists[emphasis]);
	cairo_save (cr);
	if (xtext->prefix_clip)
	{
		cairo_rectangle (cr, xtext->prefix_clip_left, y - xtext->font->ascent,
			xtext->prefix_clip_width, xtext->fontsize);
		cairo_clip (cr);
	}

	if (dofill)
	{
		xtext_draw_rectangle (xtext, cr, &xtext->bgc, x, y -
									xtext->font->ascent, str_width, xtext->fontsize);
	}

	xtext_set_source_color (cr, &xtext->fgc, 1.0);

	segment = str;
	segment_len = 0;
	p = str;
	remaining = len;
	draw_x = x;

	while (remaining > 0)
	{
		GdkPixbuf *pixbuf;
		int flag_len;
		int mbl;

		if (xtext_emoji_flag_at (xtext, p, remaining, &flag_len, &pixbuf))
		{
			int image_height;
			int image_y;
			int scale_factor = fabulor_xtext_scale_factor (
				gtk_widget_get_scale_factor (GTK_WIDGET (xtext)));

			if (segment_len > 0)
			{
				PangoLayoutLine *line;
				int segment_width;

				pango_layout_set_text (xtext->layout, segment, segment_len);
				line = pango_layout_get_line_readonly (xtext->layout, 0);
				cairo_move_to (cr, draw_x, y);
				pango_cairo_show_layout_line (cr, line);
				segment_width = backend_get_text_width_emph (xtext, (guchar *) segment, segment_len, emphasis);
				draw_x += segment_width;
			}

			if (!fabulor_xtext_device_to_logical (
				gdk_pixbuf_get_height (pixbuf), scale_factor, &image_height))
				image_height = 0;
			image_y = y - xtext->font->ascent +
				((xtext->fontsize - image_height) / 2);
			cairo_save (cr);
			cairo_translate (cr, draw_x, image_y);
			cairo_scale (cr, 1.0 / scale_factor, 1.0 / scale_factor);
			gdk_cairo_set_source_pixbuf (cr, pixbuf, 0, 0);
			cairo_paint (cr);
			cairo_restore (cr);
			draw_x += xtext_emoji_flag_width (xtext, pixbuf);
			xtext_set_source_color (cr, &xtext->fgc, 1.0);

			p += flag_len;
			remaining -= flag_len;
			segment = p;
			segment_len = 0;
			continue;
		}

		mbl = charlen (p);
		if (mbl > remaining)
			break;
		p += mbl;
		remaining -= mbl;
		segment_len += mbl;
	}

	if (segment_len > 0)
	{
		PangoLayoutLine *line;

		pango_layout_set_text (xtext->layout, segment, segment_len);
		line = pango_layout_get_line_readonly (xtext->layout, 0);
		cairo_move_to (cr, draw_x, y);
		pango_cairo_show_layout_line (cr, line);
	}
	cairo_restore (cr);

	cairo_destroy (cr);
}

static void
xtext_set_fg (GtkXText *xtext, int index)
{
	xtext->fgc = xtext->palette[index];
}

static void
xtext_set_bg (GtkXText *xtext, int index)
{
	xtext->bgc = xtext->palette[index];
}

static void
gtk_xtext_sync_palette_from_theme (GtkXText *xtext)
{
	XTextColor palette[XTEXT_COLS];

	theme_get_xtext_colors_for_widget (GTK_WIDGET (xtext), palette, G_N_ELEMENTS (palette));
	gtk_xtext_set_palette (xtext, palette);
}


static void
gtk_xtext_init (GtkXText * xtext)
{
	GtkEventController *click_controller;

	fabulor_xtext_widget_accessibility_init (GTK_WIDGET (xtext),
		_("Transcript"));
	xtext->background = fabulor_xtext_background_new ();
	xtext->decoration = fabulor_xtext_decoration_new ();
	xtext->render_target = fabulor_xtext_render_target_new ();
	xtext->selection = fabulor_xtext_selection_new (GTK_WIDGET (xtext),
		gtk_xtext_selection_text, gtk_xtext_selection_lost, NULL);
	xtext->accessible_text = fabulor_xtext_accessible_new (
		gtk_xtext_accessible_refresh, xtext);
	fabulor_xtext_accessible_attach (GTK_WIDGET (xtext),
		xtext->accessible_text);
	xtext->accessible_dirty = TRUE;
	xtext->primary_release_suppress_source = 0;
	xtext->io_tag = 0;
	xtext->add_io_tag = 0;
	xtext->scroll_tag = 0;
	xtext->max_lines = 0;
	xtext->col_back = XTEXT_BG;
	xtext->col_fore = XTEXT_FG;
	xtext->nc = 0;
	xtext->pixel_offset = 0;
	xtext->pointer_x = 0.0;
	xtext->pointer_y = 0.0;
	xtext->pointer_state = 0;
	xtext->pointer_valid = FALSE;
	xtext->selection_drag_active = FALSE;
	xtext->suppress_primary_release = FALSE;
	xtext->underline = FALSE;
	xtext->strikethrough = FALSE;
	xtext->hidden = FALSE;
	xtext->font = NULL;
	xtext->layout = NULL;
	xtext->jump_out_offset = 0;
	xtext->jump_in_offset = 0;
	xtext->ts_x = 0;
	xtext->ts_y = 0;
	xtext->clip_x = 0;
	xtext->clip_x2 = 1000000;
	xtext->clip_y = 0;
	xtext->clip_y2 = 1000000;
	xtext->urlcheck_function = NULL;
	xtext->color_paste = FALSE;
	xtext->skip_border_fills = FALSE;
	xtext->skip_stamp = FALSE;
	xtext->recycle = FALSE;
	xtext->dont_render = FALSE;
	xtext->dont_render2 = FALSE;
	xtext->hadj = NULL;
	xtext->hscroll_policy = GTK_SCROLL_MINIMUM;
	xtext->vscroll_policy = GTK_SCROLL_MINIMUM;
	gtk_widget_set_has_tooltip (GTK_WIDGET (xtext), TRUE);
	g_signal_connect (xtext, "query-tooltip",
		G_CALLBACK (gtk_xtext_query_tooltip), NULL);
	gtk_xtext_scroll_adjustments (xtext, NULL, NULL);
	fabulor_gtk_widget_on_pointer_motion_with_state (GTK_WIDGET (xtext),
		gtk_xtext_pointer_motion, gtk_xtext_pointer_leave, NULL);
	click_controller = fabulor_gtk_widget_on_multi_click_phase (
		GTK_WIDGET (xtext), GTK_PHASE_BUBBLE, gtk_xtext_button_press, NULL);
	fabulor_gtk_gesture_click_on_released (click_controller,
		gtk_xtext_button_release, NULL);
	xtext->drag_controller = fabulor_gtk_widget_on_drag (GTK_WIDGET (xtext), gtk_xtext_drag_begin,
		gtk_xtext_drag_update, gtk_xtext_drag_end, NULL);
	gtk_gesture_group (GTK_GESTURE (click_controller), GTK_GESTURE (xtext->drag_controller));
	fabulor_gtk_widget_on_scroll (GTK_WIDGET (xtext), gtk_xtext_scroll, NULL);
	fabulor_gtk_widget_on_focus_enter (GTK_WIDGET (xtext),
		gtk_xtext_focus_changed, NULL);
	fabulor_gtk_widget_on_focus_leave (GTK_WIDGET (xtext),
		gtk_xtext_focus_changed, NULL);

	fabulor_gtk_widget_add_css_class (GTK_WIDGET (xtext), "view");
	gtk_xtext_set_pointer_cursor (xtext, "text");
}

static void
gtk_xtext_adjustment_set (xtext_buffer *buf, int fire_signal)
{
	GtkAdjustment *adj = buf->xtext->adj;

	if (buf->xtext->buffer == buf)
	{
		gdouble lower = 0;
		gdouble upper = buf->num_lines;
		gdouble value = xtext_adj_get_value (adj);
		gdouble page_size;

		if (upper == 0)
			upper = 1;

		GtkAllocation allocation;

		gtk_widget_get_allocation (GTK_WIDGET (buf->xtext), &allocation);
		page_size = allocation.height / buf->xtext->fontsize;

		if (value > upper - page_size)
		{
			buf->scrollbar_down = TRUE;
			value = upper - page_size;
		}

		if (value < 0)
			value = 0;

		xtext_adjustment_apply (adj, lower, upper, value, page_size);
		xtext_adj_set_page_increment (adj, page_size);

		if (fire_signal)
		{
			g_signal_emit_by_name (adj, "value-changed");
		}
	}
}

static gint
gtk_xtext_adjustment_timeout (GtkXText * xtext)
{
	gtk_xtext_render_page (xtext);
	xtext->io_tag = 0;
	return 0;
}

static void
gtk_xtext_adjustment_changed (GtkAdjustment * adj, GtkXText * xtext)
{
	gdouble value = xtext_adj_get_value (xtext->adj);
	gdouble upper = xtext_adj_get_upper (xtext->adj);
	gdouble page_size = xtext_adj_get_page_size (xtext->adj);

	if (!gtk_widget_get_realized (GTK_WIDGET (xtext)))
		return;

	if (xtext->buffer->old_value != value)
	{
		if (value >= upper - page_size)
			xtext->buffer->scrollbar_down = TRUE;
		else
			xtext->buffer->scrollbar_down = FALSE;

		if (value + 1 == xtext->buffer->old_value ||
			 value - 1 == xtext->buffer->old_value)	/* clicked an arrow? */
		{
			if (xtext->io_tag)
			{
				g_source_remove (xtext->io_tag);
				xtext->io_tag = 0;
			}
			gtk_xtext_render_page (xtext);
		} else
		{
			if (!xtext->io_tag)
				xtext->io_tag = g_timeout_add (REFRESH_TIMEOUT,
															(GSourceFunc)
															gtk_xtext_adjustment_timeout,
															xtext);
		}
	}
	xtext->buffer->old_value = xtext_adj_get_value (adj);
	gtk_widget_trigger_tooltip_query (GTK_WIDGET (xtext));
}

static void
gtk_xtext_set_property (GObject *object, guint prop_id, const GValue *value, GParamSpec *pspec)
{
	GtkXText *xtext = GTK_XTEXT (object);
	GtkAdjustment *adj;

	switch (prop_id)
	{
	case PROP_HADJUSTMENT:
		adj = g_value_get_object (value);
		if (xtext->hadj == adj)
			break;
		if (xtext->hadj)
			g_object_unref (xtext->hadj);
		xtext->hadj = adj ? g_object_ref (adj) : NULL;
		g_object_notify (object, "hadjustment");
		break;
	case PROP_VADJUSTMENT:
		gtk_xtext_scroll_adjustments (xtext, NULL, g_value_get_object (value));
		g_object_notify (object, "vadjustment");
		break;
	case PROP_HSCROLL_POLICY:
		xtext->hscroll_policy = g_value_get_enum (value);
		g_object_notify (object, "hscroll-policy");
		break;
	case PROP_VSCROLL_POLICY:
		xtext->vscroll_policy = g_value_get_enum (value);
		g_object_notify (object, "vscroll-policy");
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

static void
gtk_xtext_get_property (GObject *object, guint prop_id, GValue *value, GParamSpec *pspec)
{
	GtkXText *xtext = GTK_XTEXT (object);

	switch (prop_id)
	{
	case PROP_HADJUSTMENT:
		g_value_set_object (value, xtext->hadj);
		break;
	case PROP_VADJUSTMENT:
		g_value_set_object (value, xtext->adj);
		break;
	case PROP_HSCROLL_POLICY:
		g_value_set_enum (value, xtext->hscroll_policy);
		break;
	case PROP_VSCROLL_POLICY:
		g_value_set_enum (value, xtext->vscroll_policy);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
		break;
	}
}

GtkWidget *
gtk_xtext_new (const XTextColor *palette, int separator)
{
	GtkXText *xtext;

	xtext = g_object_new (gtk_xtext_get_type (), NULL);
	xtext->separator = separator;
	xtext->wordwrap = TRUE;
	xtext->buffer = gtk_xtext_buffer_new (xtext);
	xtext->orig_buffer = xtext->buffer;
	gtk_xtext_accessible_schedule (xtext);

	/* Rendering is frame-driven; no manual double-buffering toggle is needed. */
	gtk_xtext_set_palette (xtext, palette);
	gtk_xtext_sync_palette_from_theme (xtext);

	return GTK_WIDGET (xtext);
}

static void
gtk_xtext_cleanup (GtkXText *xtext)
{
	if (xtext->add_io_tag)
	{
		g_source_remove (xtext->add_io_tag);
		xtext->add_io_tag = 0;
	}

	if (xtext->scroll_tag)
	{
		g_source_remove (xtext->scroll_tag);
		xtext->scroll_tag = 0;
	}

	if (xtext->io_tag)
	{
		g_source_remove (xtext->io_tag);
		xtext->io_tag = 0;
	}

	if (xtext->accessible_update_tag)
	{
		g_source_remove (xtext->accessible_update_tag);
		xtext->accessible_update_tag = 0;
	}
	if (xtext->accessible_text)
	{
		fabulor_xtext_accessible_attach (GTK_WIDGET (xtext), NULL);
		fabulor_xtext_accessible_free (xtext->accessible_text);
		xtext->accessible_text = NULL;
	}

	if (xtext->background)
	{
		fabulor_xtext_background_free (xtext->background);
		xtext->background = NULL;
	}
	if (xtext->decoration)
	{
		fabulor_xtext_decoration_free (xtext->decoration);
		xtext->decoration = NULL;
	}

	if (xtext->render_target)
	{
		fabulor_xtext_render_target_free (xtext->render_target);
		xtext->render_target = NULL;
	}

	if (xtext->selection)
	{
		fabulor_xtext_selection_free (xtext->selection);
		xtext->selection = NULL;
	}

	if (xtext->font)
	{
		backend_font_close (xtext);
		xtext->font = NULL;
	}

	if (xtext->adj)
	{
		g_signal_handlers_disconnect_matched (G_OBJECT (xtext->adj),
					G_SIGNAL_MATCH_DATA, 0, 0, NULL, NULL, xtext);
	/*	gtk_signal_disconnect_by_data (G_OBJECT (xtext->adj), xtext);*/
		g_object_unref (G_OBJECT (xtext->adj));
		xtext->adj = NULL;
	}

	if (xtext->hadj)
	{
		g_object_unref (G_OBJECT (xtext->hadj));
		xtext->hadj = NULL;
	}

	if (xtext->hand_cursor)
	{
		gtk_xtext_cursor_unref (xtext->hand_cursor);
		xtext->hand_cursor = NULL;
	}

	if (xtext->resize_cursor)
	{
		gtk_xtext_cursor_unref (xtext->resize_cursor);
		xtext->resize_cursor = NULL;
	}

	if (xtext->orig_buffer)
	{
		gtk_xtext_buffer_free (xtext->orig_buffer);
		xtext->orig_buffer = NULL;
	}
}


static void
gtk_xtext_dispose (GObject *object)
{
	GtkXText *xtext = GTK_XTEXT (object);

	gtk_xtext_cleanup (xtext);

	if (G_OBJECT_CLASS (gtk_xtext_parent_class)->dispose)
		(*G_OBJECT_CLASS (gtk_xtext_parent_class)->dispose) (object);
}

static void
gtk_xtext_finalize (GObject *object)
{
	if (G_OBJECT_CLASS (gtk_xtext_parent_class)->finalize)
		(*G_OBJECT_CLASS (gtk_xtext_parent_class)->finalize) (object);
}

static void
gtk_xtext_unrealize (GtkWidget * widget)
{
	GtkXText *xtext = GTK_XTEXT (widget);
	backend_deinit (xtext);
	if (GTK_WIDGET_CLASS (gtk_xtext_parent_class)->unrealize)
		(*GTK_WIDGET_CLASS (gtk_xtext_parent_class)->unrealize) (widget);
}


static void
gtk_xtext_realize (GtkWidget * widget)
{
	GtkXText *xtext;
	xtext = GTK_XTEXT (widget);
	if (GTK_WIDGET_CLASS (gtk_xtext_parent_class)->realize)
		(*GTK_WIDGET_CLASS (gtk_xtext_parent_class)->realize) (widget);
	xtext->depth = 32;
	xtext->light_gc.red = 1.0;
	xtext->light_gc.green = 1.0;
	xtext->light_gc.blue = 1.0;
	xtext->light_gc.alpha = 1.0;
	xtext->dark_gc.red = 0x1111 / 65535.0;
	xtext->dark_gc.green = 0x1111 / 65535.0;
	xtext->dark_gc.blue = 0x1111 / 65535.0;
	xtext->dark_gc.alpha = 1.0;
	xtext->thin_gc.red = 0x8e38 / 65535.0;
	xtext->thin_gc.green = 0x8e38 / 65535.0;
	xtext->thin_gc.blue = 0x9f38 / 65535.0;
	xtext->thin_gc.alpha = 1.0;
	xtext->marker_gc = xtext->palette[XTEXT_MARKER];
	xtext_set_fg (xtext, XTEXT_FG);
	xtext_set_bg (xtext, XTEXT_BG);
	if (fabulor_xtext_background_has_surface (xtext->background))
		xtext->ts_x = xtext->ts_y = 0;
	backend_init (xtext);
}

static void
gtk_xtext_allocate (GtkWidget *widget,
	const FabulorXTextAllocation *allocation)
{
	GtkXText *xtext = GTK_XTEXT (widget);
	int height_only = !fabulor_xtext_widget_width_changed (
		xtext->buffer->window_width, allocation->width);
	(void) allocation->baseline;
	if (gtk_widget_get_realized (GTK_WIDGET(widget)))
	{
		xtext->buffer->window_width = allocation->width;
		xtext->buffer->window_height = allocation->height;

		dontscroll (xtext->buffer);	/* force scrolling off */
		if (!height_only)
			gtk_xtext_calc_lines (xtext->buffer, FALSE);
		else
		{
			xtext->buffer->pagetop_ent = NULL;
			gtk_xtext_adjustment_set (xtext->buffer, FALSE);
		}
		if (xtext->buffer->scrollbar_down)
			xtext_adj_set_value (xtext->adj,
				xtext_adj_get_upper (xtext->adj) -
				xtext_adj_get_page_size (xtext->adj));
		gtk_widget_trigger_tooltip_query (widget);
	}
}

static int
gtk_xtext_selection_clear (xtext_buffer *buf)
{
	textentry *ent;
	int ret = 0;

	ent = buf->last_ent_start;
	while (ent)
	{
		if (ent->mark_start != -1)
			ret = 1;
		ent->mark_start = -1;
		ent->mark_end = -1;
		if (ent == buf->last_ent_end)
			break;
		ent = ent->next;
	}

	return ret;
}

static int
find_x (GtkXText *xtext, textentry *ent, int x, int subline, int indent,
	int start_offset)
{
	int line_start;
	int line_end;
	int target_x;
	int consumed_x = 0;
	GSList *list;

	line_start = gtk_xtext_find_subline (xtext, ent, subline);
	line_end = GPOINTER_TO_INT (
		g_slist_nth_data (ent->sublines, subline));
	if (line_end <= line_start || line_end > ent->str_len)
		line_end = ent->str_len;
	line_start = MIN (line_end, MAX (line_start, start_offset));
	target_x = x - indent;
	if (target_x <= 0)
		return line_start;

	for (list = ent->slp; list; list = g_slist_next (list))
	{
		offlen_t *meta = list->data;
		int segment_start;
		int segment_end;
		int offset;

		if (!meta || meta->off >= line_end ||
			meta->off + meta->len <= line_start)
			continue;
		segment_start = MAX (meta->off, line_start);
		segment_end = MIN (meta->off + meta->len, line_end);
		if (meta->emph & EMPH_HIDDEN)
			continue;

		pango_layout_set_attributes (xtext->layout,
			attr_lists[meta->emph & (EMPH_ITAL | EMPH_BOLD)]);
		offset = segment_start;
		while (offset < segment_end)
		{
			GdkPixbuf *pixbuf;
			int flag_len;
			int run_end;
			int run_width;

			if (xtext_emoji_flag_at (xtext,
				(const char *) ent->str + offset, segment_end - offset,
				&flag_len, &pixbuf))
			{
				run_width = xtext_emoji_flag_width (xtext, pixbuf);
				if (target_x < consumed_x + run_width)
					return target_x - consumed_x < run_width / 2 ?
						offset : offset + flag_len;
				consumed_x += run_width;
				offset += flag_len;
				continue;
			}

			run_end = offset;
			while (run_end < segment_end)
			{
				int char_len;
				int next_flag_len;
				GdkPixbuf *next_pixbuf;

				if (xtext_emoji_flag_at (xtext,
					(const char *) ent->str + run_end,
					segment_end - run_end, &next_flag_len, &next_pixbuf))
					break;
				char_len = charlen (ent->str + run_end);
				if (char_len <= 0 || char_len > segment_end - run_end)
				{
					run_end = segment_end;
					break;
				}
				run_end += char_len;
			}
			run_width = fabulor_xtext_layout_text_width (xtext->layout,
				(const gchar *) ent->str + offset, run_end - offset);
			if (target_x < consumed_x + run_width)
			{
				return offset + fabulor_xtext_layout_index_at_x (
					xtext->layout, (const gchar *) ent->str + offset,
					run_end - offset, target_x - consumed_x);
			}
			consumed_x += run_width;
			offset = run_end;
		}
	}

	return line_end;
}

static int
gtk_xtext_find_x (GtkXText * xtext, int x, textentry * ent, int subline,
						int line, int *out_of_bounds)
{
	int indent;
	unsigned char *str;
	XTextPrefix prefix;

	if (subline < 1)
		indent = ent->indent;
	else
		indent = xtext->buffer->indent;

	if (line > xtext_adj_get_page_size (xtext->adj) || line < 0)
	{
		*out_of_bounds = TRUE;
		return 0;
	}

	str = ent->str + gtk_xtext_find_subline (xtext, ent, subline);
	if (str >= ent->str + ent->str_len)
		return 0;

	/* Let user select left a few pixels to grab hidden text e.g. '<' */
	if (x < indent - xtext->space_width)
	{
		*out_of_bounds = 1;
		return (str - ent->str);
	}

	*out_of_bounds = 0;
	if (subline == 0 && gtk_xtext_prefix_geometry (xtext, ent, &prefix))
	{
		/* The renderer resets to the message column after a clipped prefix.
		 * Newly appended entries may have their original indent clamped to
		 * MARGIN, so walking the full hidden prefix displaces every body hit. */
		if (x >= xtext->buffer->indent)
			return find_x (xtext, ent, x, subline, xtext->buffer->indent,
				ent->left_len + 1);
		if (x < prefix.left || x >= prefix.right)
		{
			*out_of_bounds = 1;
			return 0;
		}
		/* The ellipsis belongs to the complete prefix, never the message. */
		if (x >= prefix.left + prefix.visible_width)
		{
			if (ent->nickname && ent->nickname->nick_start < ent->left_len)
				return ent->nickname->ellipsis;
			return (int) (g_utf8_find_prev_char ((char *) ent->str,
				(char *) ent->str + ent->left_len) - (char *) ent->str);
		}
		x = ent->indent + x - prefix.left;
	}

	return find_x (xtext, ent, x, subline, indent, 0);
}

static textentry *
gtk_xtext_find_char (GtkXText * xtext, int x, int y, int *off, int *out_of_bounds)
{
	textentry *ent;
	int line;
	int visible_line;
	int subline;
	int outofbounds = FALSE;

	if (!fabulor_xtext_hit_test_line (y, xtext->pixel_offset,
		xtext->fontsize, (gint) xtext_adj_get_value (xtext->adj), &line))
		return NULL;
	visible_line = line - (gint) xtext_adj_get_value (xtext->adj);
	ent = gtk_xtext_nth (xtext, line, &subline);
	if (!ent)
		return NULL;

	if (off)
		*off = gtk_xtext_find_x (xtext, x, ent, subline, visible_line,
			&outofbounds);
	if (out_of_bounds)
		*out_of_bounds = outofbounds;

	return ent;
}

static gboolean
gtk_xtext_query_tooltip (GtkWidget *widget, gint x, gint y,
	gboolean keyboard, GtkTooltip *tooltip, gpointer data)
{
	GtkXText *xtext = GTK_XTEXT (widget);
	textentry *ent;
	XTextPrefix prefix;
	int line, subline;
	int offset = 0, out = 1;
	GdkRectangle area;
	char text[128];

	(void) data;
	if (keyboard || !xtext->buffer || !xtext->font ||
		!fabulor_xtext_hit_test_line (y, xtext->pixel_offset, xtext->fontsize,
			(gint) xtext_adj_get_value (xtext->adj), &line))
		return FALSE;
	ent = gtk_xtext_nth (xtext, line, &subline);
	if (!ent)
		return FALSE;
	area.y = (line - (gint) xtext_adj_get_value (xtext->adj)) *
		xtext->fontsize - xtext->pixel_offset;
	area.height = xtext->fontsize;
	if (ent->nickname)
		offset = gtk_xtext_find_x (xtext, x, ent, subline,
			line - (int) xtext_adj_get_value (xtext->adj), &out);
	if (subline == 0 && gtk_xtext_prefix_geometry (xtext, ent, &prefix) &&
		x >= prefix.left && x < prefix.right)
	{
		unsigned char *full = gtk_xtext_strip_color (ent->str, ent->left_len,
			NULL, NULL, NULL, TRUE);
		if (ent->nickname && ent->nickname->nick_start < ent->left_len)
		{
			g_free (full);
			full = xtext_full_nickname (ent, NULL);
		}
		gtk_tooltip_set_text (tooltip, (const char *) full);
		g_free (full);
		area.x = prefix.left;
		area.width = prefix.right - prefix.left;
	}
	else if (!out && xtext_hit_shortened_nickname (ent, offset))
	{
		int start = MAX (ent->nickname->nick_start, gtk_xtext_find_subline (xtext, ent, subline));
		int end = MIN (ent->nickname->ellipsis + XTEXT_NAME_ELLIPSIS_LEN,
			gtk_xtext_find_subline (xtext, ent, subline + 1));
		unsigned char *full = xtext_full_nickname (ent, NULL);
		area.x = MAX (0, (int) x - gtk_xtext_text_width (xtext, ent->str + start, offset - start));
		area.width = MAX (1, MIN (gtk_widget_get_width (widget) - area.x,
			gtk_xtext_text_width (xtext, ent->str + start, end - start)));
		gtk_tooltip_set_text (tooltip, (const char *) full);
		g_free (full);
	}
	else if (subline == 0 && xtext->buffer->time_stamp && x >= 0 && x < xtext->stamp_width)
	{
		strftime_utf8 (text, sizeof (text), "%Y-%m-%d", ent->stamp);
		gtk_tooltip_set_text (tooltip, text);
		area.x = 0;
		area.width = xtext->stamp_width;
	}
	else if (!xtext->buffer->time_stamp && ent->stamp &&
		x >= xtext->buffer->indent)
	{
		char date[64];
		char *stamp;
		strftime_utf8 (date, sizeof (date), "%Y-%m-%d", ent->stamp);
		xtext_get_stamp_str (ent->stamp, &stamp);
		g_snprintf (text, sizeof (text), "%s %s", date, stamp);
		g_free (stamp);
		gtk_tooltip_set_text (tooltip, text);
		area.x = xtext->buffer->indent;
		area.width = gtk_widget_get_width (widget) - area.x;
	}
	else
		return FALSE;
	gtk_tooltip_set_tip_area (tooltip, &area);
	return TRUE;
}

static void
gtk_xtext_draw_sep (GtkXText * xtext, int y)
{
	int x, height;
	cairo_t *cr;
	GtkAllocation allocation;

	if (y == -1)
	{
		y = 0;
		gtk_widget_get_allocation (GTK_WIDGET (xtext), &allocation);
		height = allocation.height;
	} else
	{
		height = xtext->fontsize;
	}

	/* draw the separator line */
	if (xtext->separator && xtext->buffer->indent)
	{
		const XTextColor *light = &xtext->light_gc;
		const XTextColor *dark = &xtext->dark_gc;
		if (!xtext_begin_draw (xtext, &cr))
			return;

		x = xtext->buffer->indent - ((xtext->space_width + 1) / 2);
		if (x < 1)
		{
			cairo_destroy (cr);
			return;
		}

		if (xtext->thinline)
		{
			if (xtext->moving_separator)
				xtext_draw_line (xtext, cr, light, x, y, x, y + height);
			else
				xtext_draw_line (xtext, cr, &xtext->thin_gc, x, y, x, y + height);
		} else
		{
			if (xtext->moving_separator)
			{
				xtext_draw_line (xtext, cr, light, x - 1, y, x - 1, y + height);
				xtext_draw_line (xtext, cr, dark, x, y, x, y + height);
			} else
			{
				xtext_draw_line (xtext, cr, dark, x - 1, y, x - 1, y + height);
				xtext_draw_line (xtext, cr, light, x, y, x, y + height);
			}
		}

		cairo_destroy (cr);
	}
}

static void
gtk_xtext_draw_marker (GtkXText * xtext, textentry * ent, int y)
{
	int x, width, render_y;
	cairo_t *cr;
	GtkAllocation allocation;

	if (!fabulor_xtext_marker_position (xtext->marker,
		xtext->buffer->marker_pos, ent, ent->next, y, xtext->font->descent,
		xtext->fontsize, ent->subline_count, &render_y))
		return;

	x = 0;
	gtk_widget_get_allocation (GTK_WIDGET (xtext), &allocation);
	width = allocation.width;

	if (!xtext_begin_draw (xtext, &cr))
		return;
	xtext_draw_line (xtext, cr, &xtext->marker_gc, x, render_y, x + width, render_y);
	cairo_destroy (cr);

	if (fabulor_gtk_widget_has_toplevel_focus (GTK_WIDGET (xtext)))
	{
		xtext->buffer->marker_seen = TRUE;
	}
}

static void
gtk_xtext_render (GtkWidget *widget, const GdkRectangle *area, cairo_t *cr)
{
	GtkXText *xtext = GTK_XTEXT (widget);
	textentry *ent_start, *ent_end;
	int x, y;
	GtkAllocation allocation;
	gint64 started = fabulor_ui_profile_enabled () ?
		g_get_monotonic_time () : 0;
	cairo_t *old_cr = fabulor_xtext_render_target_exchange_context (
		xtext->render_target, cr);

	fabulor_xtext_background_begin_frame (xtext->background);

	gtk_widget_get_allocation (widget, &allocation);

	if (area->x == 0 && area->y == 0 &&
		 area->height == allocation.height &&
		 area->width == allocation.width)
	{
		dontscroll (xtext->buffer);	/* force scrolling off */
		gtk_xtext_render_page (xtext);
		goto done;
	}

	ent_start = gtk_xtext_find_char (xtext, area->x, area->y, NULL, NULL);
	if (!ent_start)
	{
		xtext_draw_bg (xtext, area->x, area->y, area->width, area->height);
		goto xit;
	}
	ent_end = gtk_xtext_find_char (xtext, area->x + area->width,
											 area->y + area->height, NULL, NULL);
	if (!ent_end)
		ent_end = xtext->buffer->text_last;

	/* can't set a clip here, because fgc/bgc are used to draw the DB too */
/*	backend_set_clip (xtext, area);*/
	xtext->clip_x = area->x;
	xtext->clip_x2 = area->x + area->width;
	xtext->clip_y = area->y;
	xtext->clip_y2 = area->y + area->height;

	/* y is the last pixel y location it rendered text at */
	y = gtk_xtext_render_ents (xtext, ent_start, ent_end);

	if (y && y < allocation.height && !ent_end->next)
	{
		GdkRectangle rect;

		rect.x = 0;
		rect.y = y;
		rect.width = allocation.width;
		rect.height = allocation.height - y;

		/* fill any space below the last line that also intersects with
			the exposure rectangle */
		if (gdk_rectangle_intersect (area, &rect, &rect))
		{
			xtext_draw_bg (xtext, rect.x, rect.y, rect.width, rect.height);
		}
	}

	/*backend_clear_clip (xtext);*/
	xtext->clip_x = 0;
	xtext->clip_x2 = 1000000;
	xtext->clip_y = 0;
	xtext->clip_y2 = 1000000;

xit:
	x = xtext->buffer->indent - ((xtext->space_width + 1) / 2);
	if (area->x <= x)
		gtk_xtext_draw_sep (xtext, -1);

done:
	fabulor_xtext_background_end_frame (xtext->background);
	fabulor_xtext_render_target_exchange_context (xtext->render_target, old_cr);
	if (started)
		fabulor_ui_profile_log ("transcript-paint",
			"total_us=%" G_GINT64_FORMAT
			" width=%d height=%d area=%d,%d,%d,%d lines=%d",
			g_get_monotonic_time () - started,
			allocation.width, allocation.height,
			area->x, area->y, area->width, area->height,
			xtext->buffer->num_lines);
}

static void
gtk_xtext_paint (GtkWidget *widget, GdkRectangle *area)
{
	/* Queue work for the widget's frame-driven paint path. */
	if (G_LIKELY (gtk_widget_get_realized (widget)))
	{
		if (area)
			fabulor_gtk_widget_queue_draw_region (widget, area->x, area->y,
				area->width, area->height);
		else
			gtk_widget_queue_draw (widget);
	}
}

static FabulorXTextRenderTarget *
gtk_xtext_get_render_target (GtkWidget *widget)
{
	return GTK_XTEXT (widget)->render_target;
}


/* render a selection that has extended or contracted upward */

static void
gtk_xtext_selection_up (GtkXText *xtext, textentry *start, textentry *end,
								int start_offset)
{
	/* render all the complete lines */
	if (start->next == end)
		gtk_xtext_render_ents (xtext, end, NULL);
	else
		gtk_xtext_render_ents (xtext, start->next, end);

	/* now the incomplete upper line */
	if (start == xtext->buffer->last_ent_start)
		xtext->jump_in_offset = xtext->buffer->last_offset_start;
	else
		xtext->jump_in_offset = start_offset;
	gtk_xtext_render_ents (xtext, start, NULL);
	xtext->jump_in_offset = 0;
}

/* render a selection that has extended or contracted downward */

static void
gtk_xtext_selection_down (GtkXText *xtext, textentry *start, textentry *end,
								  int end_offset)
{
	/* render all the complete lines */
	if (end->prev == start)
		gtk_xtext_render_ents (xtext, start, NULL);
	else
		gtk_xtext_render_ents (xtext, start, end->prev);

	/* now the incomplete bottom line */
	if (end == xtext->buffer->last_ent_end)
		xtext->jump_out_offset = xtext->buffer->last_offset_end;
	else
		xtext->jump_out_offset = end_offset;
	gtk_xtext_render_ents (xtext, end, NULL);
	xtext->jump_out_offset = 0;
}

static void
gtk_xtext_selection_render (GtkXText *xtext, textentry *start_ent, textentry *end_ent)
{
	textentry *ent;
	int start_offset = start_ent->mark_start;
	int end_offset = end_ent->mark_end;
	int start, end;

	if (!fabulor_xtext_render_target_has_active_context (
		xtext->render_target))
	{
		xtext->buffer->last_ent_start = start_ent;
		xtext->buffer->last_ent_end = end_ent;
		xtext->buffer->last_offset_start = start_offset;
		xtext->buffer->last_offset_end = end_offset;
		gtk_widget_queue_draw (GTK_WIDGET (xtext));
		return;
	}

	xtext->skip_border_fills = TRUE;
	xtext->skip_stamp = TRUE;

	/* force an optimized render if there was no previous selection */
	if (xtext->buffer->last_ent_start == NULL && start_ent == end_ent)
	{
		xtext->buffer->last_offset_start = start_offset;
		xtext->buffer->last_offset_end = end_offset;
		goto lamejump;
	}

	/* mark changed within 1 ent only? */
	if (xtext->buffer->last_ent_start == start_ent &&
		 xtext->buffer->last_ent_end == end_ent)
	{
		/* when only 1 end of the selection is changed, we can really
			save on rendering */
		if (xtext->buffer->last_offset_start == start_offset ||
			 xtext->buffer->last_offset_end == end_offset)
		{
lamejump:
			ent = end_ent;
			/* figure out where to start and end the rendering */
			if (end_offset > xtext->buffer->last_offset_end)
			{
				end = end_offset;
				start = xtext->buffer->last_offset_end;
			} else if (end_offset < xtext->buffer->last_offset_end)
			{
				end = xtext->buffer->last_offset_end;
				start = end_offset;
			} else if (start_offset < xtext->buffer->last_offset_start)
			{
				end = xtext->buffer->last_offset_start;
				start = start_offset;
				ent = start_ent;
			} else if (start_offset > xtext->buffer->last_offset_start)
			{
				end = start_offset;
				start = xtext->buffer->last_offset_start;
				ent = start_ent;
			} else
			{	/* WORD selects end up here */
				end = end_offset;
				start = start_offset;
			}
		} else
		{
			/* LINE selects end up here */
			/* so which ent actually changed? */
			ent = start_ent;
			if (xtext->buffer->last_offset_start == start_offset)
				ent = end_ent;

			end = MAX (xtext->buffer->last_offset_end, end_offset);
			start = MIN (xtext->buffer->last_offset_start, start_offset);
		}

		xtext->jump_out_offset = end;
		xtext->jump_in_offset = start;
		gtk_xtext_render_ents (xtext, ent, NULL);
		xtext->jump_out_offset = 0;
		xtext->jump_in_offset = 0;
	}
	/* marking downward? */
	else if (xtext->buffer->last_ent_start == start_ent &&
				xtext->buffer->last_offset_start == start_offset)
	{
		/* find the range that covers both old and new selection */
		ent = start_ent;
		while (ent)
		{
			if (ent == xtext->buffer->last_ent_end)
			{
				gtk_xtext_selection_down (xtext, ent, end_ent, end_offset);
				/*gtk_xtext_render_ents (xtext, ent, end_ent);*/
				break;
			}
			if (ent == end_ent)
			{
				gtk_xtext_selection_down (xtext, ent, xtext->buffer->last_ent_end, end_offset);
				/*gtk_xtext_render_ents (xtext, ent, xtext->buffer->last_ent_end);*/
				break;
			}
			ent = ent->next;
		}
	}
	/* marking upward? */
	else if (xtext->buffer->last_ent_start != NULL &&
				xtext->buffer->last_ent_end == end_ent &&
				xtext->buffer->last_offset_end == end_offset)
	{
		ent = end_ent;
		while (ent)
		{
			if (ent == start_ent && xtext->buffer->last_ent_start)
			{
				gtk_xtext_selection_up (xtext, xtext->buffer->last_ent_start, ent, start_offset);
				/*gtk_xtext_render_ents (xtext, xtext->buffer->last_ent_start, ent);*/
				break;
			}
			if (ent == xtext->buffer->last_ent_start)
			{
				gtk_xtext_selection_up (xtext, start_ent, ent, start_offset);
				/*gtk_xtext_render_ents (xtext, start_ent, ent);*/
				break;
			}
			ent = ent->prev;
		}
	}
	else	/* cross-over mark (stretched or shrunk at both ends) */
	{
		/* unrender the old mark */
		gtk_xtext_render_ents (xtext, xtext->buffer->last_ent_start, xtext->buffer->last_ent_end);
		/* now render the new mark, but skip overlaps */
		if (start_ent == xtext->buffer->last_ent_start)
		{
			/* if the new mark is a sub-set of the old, do nothing */
			if (start_ent != end_ent)
				gtk_xtext_render_ents (xtext, start_ent->next, end_ent);
		} else if (end_ent == xtext->buffer->last_ent_end)
		{
			/* if the new mark is a sub-set of the old, do nothing */
			if (start_ent != end_ent)
				gtk_xtext_render_ents (xtext, start_ent, end_ent->prev);
		} else
			gtk_xtext_render_ents (xtext, start_ent, end_ent);
	}

	xtext->buffer->last_ent_start = start_ent;
	xtext->buffer->last_ent_end = end_ent;
	xtext->buffer->last_offset_start = start_offset;
	xtext->buffer->last_offset_end = end_offset;

	xtext->skip_border_fills = FALSE;
	xtext->skip_stamp = FALSE;
}

static void
gtk_xtext_selection_apply_anchors (GtkXText *xtext, gboolean render)
{
	textentry *low_ent;
	textentry *high_ent;
	textentry *ent;
	int low_offset;
	int high_offset;
	gboolean focus_follows_anchor = FALSE;

	if (!xtext->selection_anchor_ent || !xtext->selection_focus_ent)
		return;

	if (xtext->selection_anchor_ent == xtext->selection_focus_ent)
	{
		low_ent = high_ent = xtext->selection_anchor_ent;
		low_offset = MIN (xtext->selection_anchor_offset,
			xtext->selection_focus_offset);
		high_offset = MAX (xtext->selection_anchor_offset,
			xtext->selection_focus_offset);
	}
	else
	{
		for (ent = xtext->selection_anchor_ent; ent; ent = ent->next)
		{
			if (ent == xtext->selection_focus_ent)
			{
				focus_follows_anchor = TRUE;
				break;
			}
		}
		if (focus_follows_anchor)
		{
			low_ent = xtext->selection_anchor_ent;
			low_offset = xtext->selection_anchor_offset;
			high_ent = xtext->selection_focus_ent;
			high_offset = xtext->selection_focus_offset;
		}
		else
		{
			low_ent = xtext->selection_focus_ent;
			low_offset = xtext->selection_focus_offset;
			high_ent = xtext->selection_anchor_ent;
			high_offset = xtext->selection_anchor_offset;
		}
	}

	low_offset = CLAMP (low_offset, 0, low_ent->str_len);
	high_offset = CLAMP (high_offset, 0, high_ent->str_len);
	gtk_xtext_selection_clear (xtext->buffer);
	if (low_ent == high_ent && low_offset == high_offset)
	{
		xtext->buffer->last_ent_start = NULL;
		xtext->buffer->last_ent_end = NULL;
		if (render)
			gtk_widget_queue_draw (GTK_WIDGET (xtext));
		return;
	}

	low_ent->mark_start = low_offset;
	low_ent->mark_end = low_ent == high_ent ?
		high_offset : low_ent->str_len;
	if (low_ent != high_ent)
	{
		for (ent = low_ent->next; ent && ent != high_ent; ent = ent->next)
		{
			ent->mark_start = 0;
			ent->mark_end = ent->str_len;
		}
		if (high_offset > 0)
		{
			high_ent->mark_start = 0;
			high_ent->mark_end = high_offset;
		}
	}

	if (render)
		gtk_xtext_selection_render (xtext, low_ent, high_ent);
}

static void
gtk_xtext_selection_draw (GtkXText *xtext, gboolean render)
{
	textentry *ent;
	textentry *ent_end;
	textentry *ent_start;
	int offset_start = 0;
	int offset_end = 0;
	textentry *low_ent, *high_ent;
	int low_x, low_y, low_offs;
	int high_x, high_y, high_offs, high_len;

	if (xtext->buffer->text_first == NULL)
		return;

	if (xtext->selection_drag_active && xtext->selection_anchor_ent)
	{
		xtext->selection_focus_ent = gtk_xtext_find_char (xtext,
			xtext->select_end_x, xtext->select_end_y,
			&xtext->selection_focus_offset, NULL);
		if (!xtext->selection_focus_ent)
		{
			if (xtext->select_end_y < 0)
			{
				xtext->selection_focus_ent = xtext->buffer->text_first;
				xtext->selection_focus_offset = 0;
			}
			else
			{
				xtext->selection_focus_ent = xtext->buffer->text_last;
				xtext->selection_focus_offset =
					xtext->selection_focus_ent->str_len;
			}
		}
		gtk_xtext_selection_apply_anchors (xtext, render);
		return;
	}

	ent_start = gtk_xtext_find_char (xtext, xtext->select_start_x, xtext->select_start_y, &offset_start, NULL);
	ent_end = gtk_xtext_find_char (xtext, xtext->select_end_x, xtext->select_end_y, &offset_end, NULL);
	if (ent_start == NULL && ent_end == NULL)
		return;

	if	((ent_start != ent_end && xtext->select_start_y > xtext->select_end_y) || /* different entries */
		(ent_start == ent_end && offset_start > offset_end))	/* same entry, different character offsets */
	{
		/* marking up */
		low_ent = ent_end;
		low_x = xtext->select_end_x;
		low_y = xtext->select_end_y;
		low_offs = offset_end;
		high_ent = ent_start;
		high_x = xtext->select_start_x;
		high_y = xtext->select_start_y;
		high_offs = offset_start;
	}
	else
	{
		/* marking down */
		low_ent = ent_start;
		low_x = xtext->select_start_x;
		low_y = xtext->select_start_y;
		low_offs = offset_start;
		high_ent = ent_end;
		high_x = xtext->select_end_x;
		high_y = xtext->select_end_y;
		high_offs = offset_end;
	}
	if (low_ent == NULL)
	{
		low_ent = xtext->buffer->text_first;
		low_offs = 0;
	}
	if (high_ent == NULL)
	{
		high_ent = xtext->buffer->text_last;
		high_offs = high_ent->str_len;
	}

	/* word selection */
	if (xtext->word_select)
	{
		/* a word selection cannot be started if the cursor is out of bounds in gtk_xtext_button_press */
		if (!gtk_xtext_get_word_select_range (xtext, low_x, low_y, NULL, &low_offs, NULL))
			gtk_xtext_get_word (xtext, low_x, low_y, NULL, &low_offs, NULL, NULL);

		/* in case the cursor is out of bounds we keep offset_end from gtk_xtext_find_char and fix the length */
		if (!gtk_xtext_get_word_select_range (xtext, high_x, high_y, NULL, &high_offs, &high_len) &&
			 gtk_xtext_get_word (xtext, high_x, high_y, NULL, &high_offs, &high_len, NULL) == NULL)
			high_len = high_offs == high_ent->str_len? 0: -1; /* -1 for the space, 0 if at the end */
		high_offs += high_len;
		if (low_y < 0)
			low_offs = xtext->buffer->last_offset_start;
		if (high_y > xtext->buffer->window_height)
			high_offs = xtext->buffer->last_offset_end;
	}
	/* line/ent selection */
	else if (xtext->line_select)
	{
		low_offs = 0;
		high_offs = high_ent->str_len;
	}
	/* character selection */
	else
	{
		if (low_y < 0)
			low_offs = xtext->buffer->last_offset_start;
		if (high_y > xtext->buffer->window_height)
			high_offs = xtext->buffer->last_offset_end;
	}

	/* set all the old mark_ fields to -1 */
	gtk_xtext_selection_clear (xtext->buffer);

	low_ent->mark_start = low_offs;
	low_ent->mark_end = high_offs;

	if (low_ent != high_ent)
	{
		low_ent->mark_end = low_ent->str_len;
		if (high_offs != 0)
		{
			high_ent->mark_start = 0;
			high_ent->mark_end = high_offs;
		}

		/* set all the mark_ fields of the ents within the selection */
		ent = low_ent->next;
		while (ent && ent != high_ent)
		{
			ent->mark_start = 0;
			ent->mark_end = ent->str_len;
			ent = ent->next;
		}
	}

	if (render)
		gtk_xtext_selection_render (xtext, low_ent, high_ent);
}

static int
gtk_xtext_timeout_ms (GtkXText *xtext, int pixes)
{
	int apixes = abs(pixes);

	if (apixes < 6) return 100;
	if (apixes < 12) return 50;
	if (apixes < 20) return 20;
	return 10;
}
static gint
gtk_xtext_scrolldown_timeout (GtkXText * xtext)
{
	int p_y, win_height;
	FabulorXTextGeometry geometry;
	xtext_buffer *buf = xtext->buffer;
	GtkAdjustment *adj = xtext->adj;
	if (!xtext->pointer_valid)
		return 0;
	p_y = (int) xtext->pointer_y;
	if (!fabulor_xtext_geometry_from_widget (GTK_WIDGET (xtext), &geometry))
		return 0;
	win_height = geometry.height;

	if (buf->last_ent_end == NULL ||	/* If context has changed OR */
		 buf->pagetop_ent == NULL ||	/* pagetop_ent is reset OR */
		 p_y <= win_height ||			/* pointer not below bottom margin OR */
		 xtext_adj_get_value (adj) >=
		 (xtext_adj_get_upper (adj) - xtext_adj_get_page_size (adj)))
	{
		xtext->scroll_tag = 0;
		return 0;
	}

	xtext->select_start_y -= xtext->fontsize;
	xtext->select_start_adj++;
	xtext_adj_set_value (adj, xtext_adj_get_value (adj) + 1);
	g_signal_emit_by_name (adj, "value-changed");
	gtk_xtext_selection_draw (xtext, TRUE);
	gtk_xtext_render_ents (xtext, buf->pagetop_ent->next, buf->last_ent_end);
	xtext->scroll_tag = g_timeout_add (gtk_xtext_timeout_ms (xtext, p_y - win_height),
													(GSourceFunc)
													gtk_xtext_scrolldown_timeout,
													xtext);

	return 0;
}

static gint
gtk_xtext_scrollup_timeout (GtkXText * xtext)
{
	int p_y;
	xtext_buffer *buf = xtext->buffer;
	GtkAdjustment *adj = xtext->adj;
	int delta_y;
	if (!xtext->pointer_valid)
		return 0;
	p_y = (int) xtext->pointer_y;

	if (buf->last_ent_start == NULL ||	/* If context has changed OR */
		 buf->pagetop_ent == NULL ||		/* pagetop_ent is reset OR */
		 p_y >= 0 ||							/* not above top margin OR */
		 xtext_adj_get_value (adj) == 0)	/* we're scrolled to the top */
	{
		xtext->scroll_tag = 0;
		return 0;
	}

	if (xtext_adj_get_value (adj) < 0)
	{
		delta_y = xtext_adj_get_value (adj) * xtext->fontsize;
		xtext_adj_set_value (adj, 0);
	} else {
		delta_y = xtext->fontsize;
		xtext_adj_set_value (adj, xtext_adj_get_value (adj) - 1);
	}
	xtext->select_start_y += delta_y;
	xtext->select_start_adj = xtext_adj_get_value (adj);
	g_signal_emit_by_name (adj, "value-changed");
	gtk_xtext_selection_draw (xtext, TRUE);
	gtk_xtext_render_ents (xtext, buf->pagetop_ent->prev, buf->last_ent_end);
	xtext->scroll_tag = g_timeout_add (gtk_xtext_timeout_ms (xtext, p_y),
													(GSourceFunc)
													gtk_xtext_scrollup_timeout,
													xtext);

	return 0;
}

static void
gtk_xtext_selection_update (GtkXText *xtext, int p_y, gboolean render)
{
	int win_height;
	int moved;
	FabulorXTextGeometry geometry;

	if (xtext->scroll_tag)
	{
		return;
	}

	if (!fabulor_xtext_geometry_from_widget (GTK_WIDGET (xtext), &geometry))
		return;
	win_height = geometry.height;

	/* selecting past top of window, scroll up! */
	if (p_y < 0 && xtext_adj_get_value (xtext->adj) >= 0)
	{
		gtk_xtext_scrollup_timeout (xtext);
	}

	/* selecting past bottom of window, scroll down! */
	else if (p_y > win_height &&
		 xtext_adj_get_value (xtext->adj) <
		 (xtext_adj_get_upper (xtext->adj) -
		  xtext_adj_get_page_size (xtext->adj)))
	{
		gtk_xtext_scrolldown_timeout (xtext);
	}
	else
	{
		moved = (int)xtext_adj_get_value (xtext->adj) -
			xtext->select_start_adj;
		xtext->select_start_y -= (moved * xtext->fontsize);
		xtext->select_start_adj = xtext_adj_get_value (xtext->adj);
		gtk_xtext_selection_draw (xtext, render);
	}
}

static char *
gtk_xtext_get_word (GtkXText * xtext, int x, int y, textentry ** ret_ent,
						  int *ret_off, int *ret_len, GSList **slp)
{
	textentry *ent;
	int offset;
	unsigned char *word;
	unsigned char *last, *end;
	int len;
	int out_of_bounds = 0;
	int len_to_offset = 0;

	ent = gtk_xtext_find_char (xtext, x, y, &offset, &out_of_bounds);
	if (ent == NULL || out_of_bounds || offset < 0 || offset >= ent->str_len)
		return NULL;

	if (xtext_hit_shortened_nickname (ent, offset))
	{
		XTextNickname *nick = ent->nickname;

		if (ret_ent)
			*ret_ent = ent;
		if (ret_off)
			*ret_off = nick->nick_start;
		if (ret_len)
			*ret_len = nick->ellipsis + XTEXT_NAME_ELLIPSIS_LEN - nick->nick_start;
		return (char *) gtk_xtext_strip_color (nick->original + nick->nick_start,
			nick->original_end - nick->nick_start, xtext->scratch_buffer, NULL, slp, TRUE);
	}

	word = ent->str + offset;
	while ((word = g_utf8_find_prev_char (ent->str, word)))
	{
		if (is_del (*word))
		{
			word++;
			len_to_offset--;
			break;
		}
		len_to_offset += charlen (word);
	}
	if (!word)
		word = ent->str;

	/* remove color characters from the length */
	gtk_xtext_strip_color (word, len_to_offset, xtext->scratch_buffer, &len_to_offset, NULL, FALSE);

	last = word;
	end = ent->str + ent->str_len;
	len = 0;
	do
	{
		if (is_del (*last))
			break;
		len += charlen (last);
		last = g_utf8_find_next_char (last, end);
	}
	while (last);

	if (len > 0 && word[len-1]=='.')
		len--;

	if (ret_ent)
		*ret_ent = ent;
	if (ret_off)
		*ret_off = word - ent->str;
	if (ret_len)
		*ret_len = len;		/* Length before stripping */

	word = gtk_xtext_strip_color (word, len, xtext->scratch_buffer, NULL, slp, FALSE);

	/* avoid turning the cursor into a hand for non-url part of the word */
	if (xtext->urlcheck_function && xtext->urlcheck_function (GTK_WIDGET (xtext), word))
	{
		int start, end;
		url_last (&start, &end);

		/* make sure we're not before the start of the match */
		if (len_to_offset < start)
			return NULL;

		/* and not after it */
		if (len_to_offset - start >= end - start)
			return NULL;
	}

	return word;
}

static gboolean
gtk_xtext_word_select_char (const unsigned char *ch)
{
	gunichar uc;

	if (!ch || !*ch)
		return FALSE;

	uc = g_utf8_get_char_validated ((const gchar *)ch, -1);
	if (uc == (gunichar)-1 || uc == (gunichar)-2)
		return FALSE;
	return g_unichar_isalnum (uc) || uc == '_' || uc == '-';
}

static gboolean
gtk_xtext_get_word_select_range (GtkXText *xtext, int x, int y, textentry **ret_ent, int *ret_off, int *ret_len)
{
	textentry *ent;
	int offset, out;
	unsigned char *start, *end;

	ent = gtk_xtext_find_char (xtext, x, y, &offset, &out);
	if (!ent || offset < 0 || offset >= ent->str_len)
		return FALSE;

	if (!out && xtext_hit_shortened_nickname (ent, offset))
	{
		if (ret_ent)
			*ret_ent = ent;
		if (ret_off)
			*ret_off = ent->nickname->nick_start;
		if (ret_len)
			*ret_len = ent->nickname->ellipsis + XTEXT_NAME_ELLIPSIS_LEN - ent->nickname->nick_start;
		return TRUE;
	}

	start = ent->str + offset;
	end = g_utf8_find_next_char (start, ent->str + ent->str_len);
	if (!gtk_xtext_word_select_char (start))
		return FALSE;

	while (start > ent->str)
	{
		unsigned char *prev = g_utf8_find_prev_char (ent->str, start);
		if (!prev || !gtk_xtext_word_select_char (prev))
			break;
		start = prev;
	}

	while (end && end < ent->str + ent->str_len && gtk_xtext_word_select_char (end))
		end = g_utf8_find_next_char (end, ent->str + ent->str_len);

	if (ret_ent)
		*ret_ent = ent;
	if (ret_off)
		*ret_off = (int)(start - ent->str);
	if (ret_len)
		*ret_len = (int)(end - start);

	return TRUE;
}

static void
gtk_xtext_unrender_hilight (GtkXText *xtext)
{
	textentry *entry = (textentry *) fabulor_xtext_decoration_hover_entry (
		xtext->decoration);

	fabulor_xtext_decoration_begin_hover_render (xtext->decoration, TRUE);
	xtext->skip_border_fills = TRUE;
	xtext->skip_stamp = TRUE;

	gtk_xtext_render_ents (xtext, entry, NULL);

	xtext->skip_border_fills = FALSE;
	xtext->skip_stamp = FALSE;
	fabulor_xtext_decoration_end_hover_render (xtext->decoration);
}

static void
gtk_xtext_set_pointer_cursor (GtkXText *xtext, const gchar *name)
{
	gtk_widget_set_cursor_from_name (GTK_WIDGET (xtext), name);
}

static gboolean
gtk_xtext_leave (GtkWidget *widget)
{
	GtkXText *xtext = GTK_XTEXT (widget);

	if (xtext->cursor_hand)
	{
		gtk_xtext_unrender_hilight (xtext);
		xtext->cursor_hand = FALSE;
		gtk_xtext_set_pointer_cursor (xtext, "text");
		fabulor_xtext_decoration_clear_hover (xtext->decoration);
	}

	if (xtext->cursor_resize)
	{
		gtk_xtext_unrender_hilight (xtext);
		xtext->cursor_resize = FALSE;
		gtk_xtext_set_pointer_cursor (xtext, "text");
		fabulor_xtext_decoration_clear_hover (xtext->decoration);
	}

	if (xtext->tooltip_stamp_set)
	{
		gtk_widget_set_tooltip_text (widget, NULL);
		xtext->tooltip_stamp_set = FALSE;
	}

	return FALSE;
}

static void
gtk_xtext_pointer_leave (GtkWidget *widget, gpointer user_data)
{
	(void) user_data;
	gtk_xtext_leave (widget);
}

/* check if we should mark time stamps, and if a redraw is needed */

static gboolean
gtk_xtext_check_mark_stamp (GtkXText *xtext, GdkModifierType mask)
{
	gboolean redraw = FALSE;

	if ((mask & STATE_SHIFT || prefs.hex_text_autocopy_stamp)
	    && (!prefs.hex_stamp_text || prefs.hex_text_indent))
	{
		if (!xtext->mark_stamp)
		{
			redraw = TRUE;	/* must redraw all */
			xtext->mark_stamp = TRUE;
		}
	} else
	{
		if (xtext->mark_stamp)
		{
			redraw = TRUE;	/* must redraw all */
			xtext->mark_stamp = FALSE;
		}
	}
	return redraw;
}

static int
gtk_xtext_get_word_adjust (GtkXText *xtext, int x, int y, textentry **word_ent, int *offset, int *len)
{
	GSList *slp = NULL;
	unsigned char *word;
	int word_type = 0;

	word = gtk_xtext_get_word (xtext, x, y, word_ent, offset, len, &slp);
	if (word)
	{
		int laststart, lastend;

		word_type = xtext->urlcheck_function (GTK_WIDGET (xtext), word);
		if (word_type > 0)
		{
			textentry *ent = *word_ent;
			gboolean shortened = xtext_hit_shortened_nickname (ent, *offset);
			int span = shortened ? ent->nickname->original_end - *offset : *len;

			if (!url_last (&laststart, &lastend) ||
				!fabulor_xtext_hit_test_adjust_match (slp, laststart, lastend,
					offset, &span))
				word_type = 0;
			else if (shortened)
			{
				int end = xtext_offset_to_display (ent, *offset + span, TRUE);
				*offset = xtext_offset_to_display (ent, *offset, FALSE);
				*len = end - *offset;
			}
			else
				*len = span;
		}
	}
	g_slist_free_full (slp, g_free);

	return word_type;
}

static void
gtk_xtext_get_hit (GtkXText *xtext, int x, int y, FabulorXTextHit *hit)
{
	unsigned char *word;
	gint word_type = 0;
	gint match_start = 0;
	gint match_end = 0;

	word = gtk_xtext_get_word (xtext, x, y, NULL, NULL, NULL, NULL);
	if (word && xtext->urlcheck_function)
	{
		word_type = xtext->urlcheck_function (GTK_WIDGET (xtext), word);
		if (word_type > 0 && !url_last (&match_start, &match_end))
			word_type = 0;
	}
	fabulor_xtext_hit_init (hit, (gchar *) word, word_type, match_start,
		match_end);
}

static gboolean
gtk_xtext_motion (GtkWidget *widget, gdouble event_x, gdouble event_y,
	GdkModifierType state)
{
	GtkXText *xtext = GTK_XTEXT (widget);
	int redraw, tmp, offset, len;
	int x = (int) event_x;
	int y = (int) event_y;
	textentry *word_ent;
	int word_type;
	FabulorXTextGeometry geometry;

	if (!fabulor_xtext_geometry_from_widget (widget, &geometry))
		return FALSE;
	xtext->pointer_x = event_x;
	xtext->pointer_y = event_y;
	xtext->pointer_state = state;
	xtext->pointer_valid = TRUE;

	if (xtext->moving_separator)
	{
		if (x < (3 * geometry.width) / 5 && x > 15)
		{
			tmp = xtext->buffer->indent;
			xtext->buffer->indent = x;
			gtk_xtext_fix_indent (xtext->buffer);
			if (tmp != xtext->buffer->indent)
			{
				gtk_xtext_recalc_widths (xtext->buffer, FALSE);
				if (xtext->buffer->scrollbar_down)
					xtext_adj_set_value (xtext->adj,
						xtext_adj_get_upper (xtext->adj) -
						xtext_adj_get_page_size (xtext->adj));
				if (!xtext->io_tag)
					xtext->io_tag = g_timeout_add (REFRESH_TIMEOUT,
																(GSourceFunc)
																gtk_xtext_adjustment_timeout,
																xtext);
			}
		}
		return FALSE;
	}

	if (xtext->button_down)
	{
		redraw = gtk_xtext_check_mark_stamp (xtext, state);
		/*gdk_pointer_grab (widget->window, TRUE,
									GDK_BUTTON_RELEASE_MASK |
									GDK_BUTTON_MOTION_MASK, NULL, NULL, 0);*/
		xtext->select_end_x = x;
		xtext->select_end_y = y;
		gtk_xtext_selection_update (xtext, y, !redraw);

		/* user has pressed or released SHIFT, must redraw entire selection */
		if (redraw)
		{
			xtext->force_stamp = TRUE;
			gtk_xtext_render_ents (xtext, xtext->buffer->last_ent_start,
										  xtext->buffer->last_ent_end);
			xtext->force_stamp = FALSE;
		}
		return FALSE;
	}

	if (fabulor_xtext_hit_test_separator (xtext->separator,
		xtext->buffer->indent, xtext->space_width, x))
	{
		if (!xtext->cursor_resize)
		{
			gtk_xtext_set_pointer_cursor (xtext, "col-resize");
			xtext->cursor_hand = FALSE;
			xtext->cursor_resize = TRUE;
		}
		return FALSE;
	}

	if (xtext->urlcheck_function == NULL)
		goto tooltip_check;

	word_type = gtk_xtext_get_word_adjust (xtext, x, y, &word_ent, &offset, &len);
	if (word_type > 0)
	{
		if (!xtext->cursor_hand ||
			 !fabulor_xtext_decoration_hover_equals (xtext->decoration,
				word_ent, offset, offset + len))
		{
			if (!xtext->cursor_hand)
			{
				gtk_xtext_set_pointer_cursor (xtext, "pointer");
				xtext->cursor_hand = TRUE;
				xtext->cursor_resize = FALSE;
			}

			/* un-render the old hilight */
			if (fabulor_xtext_decoration_has_hover (xtext->decoration))
				gtk_xtext_unrender_hilight (xtext);

			fabulor_xtext_decoration_set_hover (xtext->decoration, word_ent,
				offset, offset + len);

			xtext->skip_border_fills = TRUE;
			fabulor_xtext_decoration_begin_hover_render (xtext->decoration,
				FALSE);
			xtext->skip_stamp = TRUE;

			gtk_xtext_render_ents (xtext, word_ent, NULL);

			xtext->skip_border_fills = FALSE;
			xtext->skip_stamp = FALSE;
			fabulor_xtext_decoration_end_hover_render (xtext->decoration);
		}
		return FALSE;
	}

tooltip_check:
	/* query-tooltip resolves the current row and geometry on demand. */

	gtk_xtext_leave (widget);
	gtk_xtext_set_pointer_cursor (xtext, "text");

	return FALSE;
}

static void
gtk_xtext_pointer_motion (GtkWidget *widget, gdouble x, gdouble y,
	GdkModifierType state, gpointer user_data)
{
	(void) user_data;
	gtk_xtext_motion (widget, x, y, state);
}

static void
gtk_xtext_set_clip_owner (GtkWidget *xtext, guint32 event_time)
{
	char *str;
	int len;

	if (GTK_XTEXT (xtext)->selection_buffer &&
		GTK_XTEXT (xtext)->selection_buffer != GTK_XTEXT (xtext)->buffer)
		gtk_xtext_selection_clear (GTK_XTEXT (xtext)->selection_buffer);

	GTK_XTEXT (xtext)->selection_buffer = GTK_XTEXT (xtext)->buffer;

	str = gtk_xtext_selection_get_text (GTK_XTEXT (xtext), &len);
	if (str)
	{
		if (str[0])
			fabulor_xtext_selection_publish (GTK_XTEXT (xtext)->selection,
				str, len, event_time);

		g_free (str);
	}
}

void
gtk_xtext_copy_selection (GtkXText *xtext)
{
	gtk_xtext_set_clip_owner (GTK_WIDGET (xtext), GDK_CURRENT_TIME);
}

static void
gtk_xtext_unselect (GtkXText *xtext)
{
	xtext_buffer *buf = xtext->buffer;

	xtext->skip_border_fills = TRUE;
	xtext->skip_stamp = TRUE;

	xtext->jump_in_offset = buf->last_ent_start->mark_start;
	/* just a single ent was marked? */
	if (buf->last_ent_start == buf->last_ent_end)
	{
		xtext->jump_out_offset = buf->last_ent_start->mark_end;
		buf->last_ent_end = NULL;
	}

	gtk_xtext_selection_clear (xtext->buffer);

	/* FIXME: use jump_out on multi-line selects too! */
	xtext->jump_in_offset = 0;
	xtext->jump_out_offset = 0;
	gtk_xtext_render_ents (xtext, buf->last_ent_start, buf->last_ent_end);

	xtext->skip_border_fills = FALSE;
	xtext->skip_stamp = FALSE;

	xtext->buffer->last_ent_start = NULL;
	xtext->buffer->last_ent_end = NULL;
	xtext->selection_anchor_ent = NULL;
	xtext->selection_focus_ent = NULL;
	xtext->selection_anchor_offset = 0;
	xtext->selection_focus_offset = 0;
}

static gboolean
gtk_xtext_button_release (GtkWidget *widget, guint button, gdouble x,
	gdouble y, GdkModifierType state, gpointer user_data)
{
	GtkXText *xtext = GTK_XTEXT (widget);
	FabulorXTextClick click = { button, 1, x, y, state };
	FabulorXTextHit hit;
	int old;
	int event_x = (int) x;
	int event_y = (int) y;
	FabulorXTextGeometry geometry;

	(void) user_data;
	if (button == 1 && xtext->suppress_primary_release)
	{
		xtext->suppress_primary_release = FALSE;
		if (xtext->primary_release_suppress_source)
		{
			g_source_remove (xtext->primary_release_suppress_source);
			xtext->primary_release_suppress_source = 0;
		}
		return TRUE;
	}
	if (!fabulor_xtext_geometry_from_widget (widget, &geometry))
		return FALSE;
	if (button == 1 && xtext->selection_drag_active)
		return FALSE;

	if (xtext->moving_separator)
	{
		xtext->moving_separator = FALSE;
		old = xtext->buffer->indent;
		if (x < (4 * geometry.width) / 5 && x > 15)
			xtext->buffer->indent = (int) x;
		gtk_xtext_fix_indent (xtext->buffer);
		if (xtext->buffer->indent != old)
		{
			gtk_xtext_recalc_widths (xtext->buffer, FALSE);
			gtk_xtext_adjustment_set (xtext->buffer, TRUE);
			gtk_xtext_render_page (xtext);
		} else
			gtk_xtext_draw_sep (xtext, -1);
		return TRUE;
	}

	if (button == 1)
	{
		xtext->button_down = FALSE;
		if (xtext->scroll_tag)
		{
			g_source_remove (xtext->scroll_tag);
			xtext->scroll_tag = 0;
		}

		/*gdk_pointer_ungrab (0);*/

		/* got a new selection? */
		if (xtext->buffer->last_ent_start)
		{
			xtext->color_paste = FALSE;
			if (state & STATE_CTRL || prefs.hex_text_autocopy_color)
				xtext->color_paste = TRUE;
			if (prefs.hex_text_autocopy_text)
			{
				gtk_xtext_set_clip_owner (GTK_WIDGET (xtext), GDK_CURRENT_TIME);
			}
		}

		if (xtext->word_select || xtext->line_select)
		{
			xtext->word_select = FALSE;
			xtext->line_select = FALSE;
			return TRUE;
		}

		if (xtext->select_start_x == event_x &&
			 xtext->select_start_y == event_y &&
			 xtext->buffer->last_ent_start)
		{
			gtk_xtext_unselect (xtext);
			xtext->mark_stamp = FALSE;
			return TRUE;
		}

		if (!gtk_xtext_is_selecting (xtext))
		{
			gtk_xtext_get_hit (xtext, event_x, event_y, &hit);
			g_signal_emit (G_OBJECT (xtext), xtext_signals[WORD_CLICK], 0,
				&hit, &click);
		}
		return TRUE;
	}

	return FALSE;
}

static gboolean
gtk_xtext_button_press (GtkWidget *widget, guint button, guint n_press,
	gdouble event_x, gdouble event_y, GdkModifierType state,
	gpointer user_data)
{
	GtkXText *xtext = GTK_XTEXT (widget);
	FabulorXTextClick click = { button, n_press, event_x, event_y, state };
	FabulorXTextHit hit;
	FabulorXTextSelectionPress selection_press;
	textentry *ent;
	int offset, len;
	int x = (int) event_x;
	int y = (int) event_y;

	(void) user_data;
	xtext->pointer_x = event_x;
	xtext->pointer_y = event_y;
	xtext->pointer_state = state;
	xtext->pointer_valid = TRUE;

	if (button == 3 || button == 2) /* right/middle click */
	{
		gtk_xtext_get_hit (xtext, x, y, &hit);
		if (hit.word == NULL)
			fabulor_xtext_hit_init (&hit, "", 0, 0, 0);
		g_signal_emit (G_OBJECT (xtext), xtext_signals[WORD_CLICK], 0,
			&hit, &click);
		return TRUE;
	}

	if (button != 1)
		return FALSE;

	xtext->word_select = FALSE;
	xtext->line_select = FALSE;
	xtext->select_start_x = x;
	xtext->select_start_y = y;
	xtext->select_start_adj = xtext_adj_get_value (xtext->adj);
	if (xtext->buffer->last_ent_start)
	{
		gtk_xtext_unselect (xtext);
		xtext->mark_stamp = FALSE;
	}

	if (fabulor_xtext_hit_test_separator (xtext->separator,
		xtext->buffer->indent, xtext->space_width, x))
		return FALSE;

	selection_press = fabulor_xtext_selection_press (button, n_press);
	if (selection_press == FABULOR_XTEXT_SELECTION_PRESS_WORD)
	{
		if (!gtk_xtext_get_word_select_range (xtext, x, y, &ent, &offset, &len) &&
			!gtk_xtext_get_word (xtext, x, y, &ent, &offset, &len, NULL))
			return FALSE;
		xtext->word_select = len > 0;
	}
	else if (selection_press == FABULOR_XTEXT_SELECTION_PRESS_LINE)
	{
		if (!gtk_xtext_get_word (xtext, x, y, &ent, NULL, NULL, NULL))
			return FALSE;
		offset = 0;
		len = ent->str_len;
		xtext->line_select = len > 0;
	}
	else
		return FALSE;

	if (len > 0)
	{
		gtk_xtext_check_mark_stamp (xtext, state);
		ent->mark_start = offset;
		ent->mark_end = offset + len;
		gtk_xtext_selection_render (xtext, ent, ent);
	}

	return FALSE;
}

static gboolean
gtk_xtext_drag_begin (GtkWidget *widget, gdouble event_x, gdouble event_y,
	GdkModifierType state, gpointer user_data)
{
	GtkXText *xtext = GTK_XTEXT (widget);
	int x = (int) event_x;
	int y = (int) event_y;

	(void) user_data;
	xtext->pointer_x = event_x;
	xtext->pointer_y = event_y;
	xtext->pointer_state = state;
	xtext->pointer_valid = TRUE;
	xtext->select_start_x = x;
	xtext->select_start_y = y;

	if (fabulor_xtext_hit_test_separator (xtext->separator,
		xtext->buffer->indent, xtext->space_width, x))
	{
		xtext->moving_separator = TRUE;
		/* draw the separator line */
		gtk_xtext_draw_sep (xtext, -1);
		return TRUE;
	}

	/* Let the click controller see the press before claiming a text drag. */
	return FALSE;
}

static void
gtk_xtext_drag_update (GtkWidget *widget, gdouble x, gdouble y,
	GdkModifierType state, gpointer user_data)
{
	GtkXText *xtext = GTK_XTEXT (widget);

	(void) user_data;
	if (!xtext->selection_drag_active && !xtext->moving_separator)
	{
		textentry *anchor_ent;
		int anchor_offset;

		if ((int) x == xtext->select_start_x && (int) y == xtext->select_start_y)
			return;
		/* Keep a multi-click selection through small pointer movements. */
		if ((xtext->word_select || xtext->line_select) &&
			!gtk_drag_check_threshold (widget, xtext->select_start_x,
				xtext->select_start_y, (int) x, (int) y))
			return;
		anchor_ent = gtk_xtext_find_char (xtext, xtext->select_start_x,
			xtext->select_start_y, &anchor_offset, NULL);
		if (!anchor_ent)
			return;

		if (xtext->buffer->last_ent_start)
		{
			gtk_xtext_unselect (xtext);
			xtext->mark_stamp = FALSE;
		}
		xtext->word_select = FALSE;
		xtext->line_select = FALSE;
		xtext->selection_drag_active = TRUE;
		xtext->button_down = TRUE;
		xtext->select_start_adj = xtext_adj_get_value (xtext->adj);
		xtext->selection_anchor_ent = anchor_ent;
		xtext->selection_focus_ent = anchor_ent;
		xtext->selection_anchor_offset = anchor_offset;
		xtext->selection_focus_offset = anchor_offset;
		gtk_gesture_set_state (GTK_GESTURE (xtext->drag_controller), GTK_EVENT_SEQUENCE_CLAIMED);
	}
	gtk_xtext_motion (widget, x, y, state | GDK_BUTTON1_MASK);
}

static gboolean
gtk_xtext_primary_release_suppression_clear (gpointer data)
{
	GtkXText *xtext = data;

	xtext->suppress_primary_release = FALSE;
	xtext->primary_release_suppress_source = 0;
	return G_SOURCE_REMOVE;
}

static void
gtk_xtext_drag_end (GtkWidget *widget, gdouble x, gdouble y,
	GdkModifierType state, gpointer user_data)
{
	GtkXText *xtext = GTK_XTEXT (widget);

	(void) user_data;
	if (!xtext->selection_drag_active && !xtext->moving_separator)
		return;
	gtk_xtext_motion (widget, x, y, state | GDK_BUTTON1_MASK);
	xtext->selection_drag_active = FALSE;
	(void) gtk_xtext_button_release (widget, 1, x, y, state, NULL);
	xtext->suppress_primary_release = TRUE;
	if (xtext->primary_release_suppress_source == 0)
	{
		xtext->primary_release_suppress_source = g_idle_add_full (
			G_PRIORITY_DEFAULT_IDLE,
			gtk_xtext_primary_release_suppression_clear,
			g_object_ref (xtext), g_object_unref);
		g_source_set_name_by_id (xtext->primary_release_suppress_source,
			"[fabulor] xtext primary release suppression");
	}
}

static gboolean
gtk_xtext_is_selecting (GtkXText *xtext)
{
	textentry *ent;
	xtext_buffer *buf;

	buf = xtext->selection_buffer;
	if (!buf)
		return FALSE;

	for (ent = buf->last_ent_start; ent; ent = ent->next)
	{
		if (ent->mark_start != -1 && ent->mark_end - ent->mark_start > 0)
			return TRUE;

		if (ent == buf->last_ent_end)
			break;
	}

	return FALSE;
}

static gchar *
gtk_xtext_selection_text (GtkWidget *widget, gint *length,
	gpointer user_data)
{
	(void) user_data;
	return gtk_xtext_selection_get_text (GTK_XTEXT (widget), length);
}

static void
gtk_xtext_selection_lost (GtkWidget *widget, gpointer user_data)
{
	(void) user_data;
#ifndef WIN32
	if (GTK_XTEXT (widget)->buffer->last_ent_start)
		gtk_xtext_unselect (GTK_XTEXT (widget));
#else
	(void) widget;
#endif
}

static char *
gtk_xtext_selection_get_text (GtkXText *xtext, int *len_ret)
{
	textentry *ent;
	char *txt;
	char *pos;
	char *stripped;
	int len;
	int first = TRUE;
	xtext_buffer *buf;

	buf = xtext->selection_buffer;
	if (!buf)
		return NULL;

	/* first find out how much we need to malloc ... */
	len = 0;
	ent = buf->last_ent_start;
	while (ent)
	{
		if (ent->mark_start != -1)
		{
			/* include timestamp? */
			if (ent->mark_start == 0 && xtext->mark_stamp)
			{
				char *time_str;
				int stamp_size = xtext_get_stamp_str (ent->stamp, &time_str);
				g_free (time_str);
				len += stamp_size;
			}

			if (ent->mark_end - ent->mark_start > 0)
				len += xtext_offset_to_original (ent, ent->mark_end) -
					xtext_offset_to_original (ent, ent->mark_start) + 1;
			else
				len++;
		}
		if (ent == buf->last_ent_end)
			break;
		ent = ent->next;
	}

	if (len < 1)
		return NULL;

	/* now allocate mem and copy buffer */
	pos = txt = g_malloc (len);
	ent = buf->last_ent_start;
	while (ent)
	{
		if (ent->mark_start != -1)
		{
			if (!first)
			{
				*pos = '\n';
				pos++;
			}
			first = FALSE;
			if (ent->mark_end - ent->mark_start > 0)
			{
				int start = xtext_offset_to_original (ent, ent->mark_start);
				int end = xtext_offset_to_original (ent, ent->mark_end);

				/* include timestamp? */
				if (ent->mark_start == 0 && xtext->mark_stamp)
				{
					char *time_str;
					int stamp_size = xtext_get_stamp_str (ent->stamp, &time_str);
					memcpy (pos, time_str, stamp_size);
					g_free (time_str);
					pos += stamp_size;
				}

				memcpy (pos, xtext_entry_original (ent) + start, end - start);
				pos += end - start;
			}
		}
		if (ent == buf->last_ent_end)
			break;
		ent = ent->next;
	}
	*pos = 0;

	if (xtext->color_paste)
	{
		/*stripped = gtk_xtext_conv_color (txt, strlen (txt), &len);*/
		stripped = txt;
		len = strlen (txt);
	}
	else
	{
		stripped = gtk_xtext_strip_color (txt, strlen (txt), NULL, &len, NULL, FALSE);
		g_free (txt);
	}

	*len_ret = len;
	return stripped;
}

static gboolean
gtk_xtext_scroll (GtkWidget *widget, gdouble dx, gdouble dy,
	gpointer user_data)
{
	GtkXText *xtext = GTK_XTEXT (widget);
	gfloat new_value;
	gfloat step;
	int direction = fabulor_xtext_scroll_direction (dy);
	int speed = prefs.hex_gui_mouse_scroll_speed;
	(void) dx;
	(void) user_data;

	if (speed < 1)
		speed = 1;
	step = (xtext_adj_get_page_increment (xtext->adj) * speed) / 100.0f;

	if (direction < 0)
	{
		new_value = xtext_adj_get_value (xtext->adj) -
			step;
		if (new_value < xtext_adj_get_lower (xtext->adj))
			new_value = xtext_adj_get_lower (xtext->adj);
		xtext_adj_set_value (xtext->adj, new_value);
	}
	else if (direction > 0)
	{
		new_value = xtext_adj_get_value (xtext->adj) +
			step;
		if (new_value > (xtext_adj_get_upper (xtext->adj) -
			xtext_adj_get_page_size (xtext->adj)))
			new_value = xtext_adj_get_upper (xtext->adj) -
				xtext_adj_get_page_size (xtext->adj);
		xtext_adj_set_value (xtext->adj, new_value);
	}

	return direction != 0;
}

static void
gtk_xtext_focus_changed (GtkWidget *widget, gpointer user_data)
{
	(void) user_data;
	gtk_widget_queue_draw (widget);
}

static void
gtk_xtext_scroll_adjustments (GtkXText *xtext, GtkAdjustment *hadj, GtkAdjustment *vadj)
{
	/* hadj is ignored entirely */

	if (vadj)
		g_return_if_fail (GTK_IS_ADJUSTMENT (vadj));
	else
		vadj = GTK_ADJUSTMENT(gtk_adjustment_new (0, 0, 1, 1, 1, 1));

	if (xtext->adj && (xtext->adj != vadj))
	{
		g_signal_handlers_disconnect_by_func (xtext->adj,
								gtk_xtext_adjustment_changed,
								xtext);
		g_object_unref (xtext->adj);
	}

	if (xtext->adj != vadj)
	{
		xtext->adj = vadj;
		if (g_object_is_floating (xtext->adj))
			g_object_ref_sink (xtext->adj);
		else
			g_object_ref (xtext->adj);

		xtext->vc_signal_tag = g_signal_connect (xtext->adj, "value-changed",
							G_CALLBACK (gtk_xtext_adjustment_changed),
							xtext);

		gtk_xtext_adjustment_changed (xtext->adj, xtext);
	}
}

static void
gtk_xtext_class_init (GtkXTextClass * class)
{
	GtkWidgetClass *widget_class;
	GtkXTextClass *xtext_class;
	GObjectClass *object_class;
	static const FabulorXTextWidgetCallbacks widget_callbacks = {
		gtk_xtext_realize,
		gtk_xtext_unrealize,
		gtk_xtext_allocate,
		gtk_xtext_render,
		gtk_xtext_get_render_target
	};

	object_class = G_OBJECT_CLASS (class);
	widget_class = (GtkWidgetClass *) class;
	xtext_class = (GtkXTextClass *) class;

	object_class->set_property = gtk_xtext_set_property;
	object_class->get_property = gtk_xtext_get_property;
	g_object_class_override_property (object_class, PROP_HADJUSTMENT, "hadjustment");
	g_object_class_override_property (object_class, PROP_VADJUSTMENT, "vadjustment");
	g_object_class_override_property (object_class, PROP_HSCROLL_POLICY, "hscroll-policy");
	g_object_class_override_property (object_class, PROP_VSCROLL_POLICY, "vscroll-policy");

	xtext_signals[WORD_CLICK] =
		g_signal_new ("word_click",
							G_TYPE_FROM_CLASS (object_class),
							G_SIGNAL_RUN_FIRST | G_SIGNAL_ACTION,
							G_STRUCT_OFFSET (GtkXTextClass, word_click),
							NULL, NULL,
							_fabulor_marshal_VOID__POINTER_POINTER,
							G_TYPE_NONE,
							2, G_TYPE_POINTER, G_TYPE_POINTER);
	xtext_signals[SET_SCROLL_ADJUSTMENTS] =
		g_signal_new ("set_scroll_adjustments",
							G_OBJECT_CLASS_TYPE (object_class),
							G_SIGNAL_RUN_LAST | G_SIGNAL_ACTION,
							G_STRUCT_OFFSET (GtkXTextClass, set_scroll_adjustments),
							NULL, NULL,
							_fabulor_marshal_VOID__OBJECT_OBJECT,
							G_TYPE_NONE,
							2, GTK_TYPE_ADJUSTMENT, GTK_TYPE_ADJUSTMENT);

	object_class->dispose = gtk_xtext_dispose;
	object_class->finalize = gtk_xtext_finalize;

	fabulor_xtext_widget_class_install (widget_class, &widget_callbacks);

	xtext_class->word_click = NULL;
	xtext_class->set_scroll_adjustments = gtk_xtext_scroll_adjustments;
}

/* strip MIRC colors and other attribs. */

/* CL: needs to strip hidden when called by gtk_xtext_text_width, but not when copying text */

typedef struct chunk_s {
	GSList *slp;
	int off1, len1, emph;
	offlen_t meta;
} chunk_t;

static void
xtext_do_chunk(chunk_t *c)
{
	offlen_t *meta;

	if (c->len1 == 0)
		return;

	meta = g_new (offlen_t, 1);
	meta->off = c->off1;
	meta->len = c->len1;
	meta->emph = c->emph;
	meta->width = 0;
	c->slp = g_slist_append (c->slp, meta);

	c->len1 = 0;
}

static unsigned char *
gtk_xtext_strip_color (unsigned char *text, int len, unsigned char *outbuf,
							  int *newlen, GSList **slpp, int strip_hidden)
{
	chunk_t c;
	int i = 0;
	int rcol = 0, bgcol = 0;
	int hidden = FALSE;
	unsigned char *new_str;
	unsigned char *text0 = text;
	int mbl;	/* multi-byte length */

	if (outbuf == NULL)
		new_str = g_malloc (len + 2);
	else
		new_str = outbuf;

	c.slp = NULL;
	c.off1 = 0;
	c.len1 = 0;
	c.emph = 0;
	while (len > 0)
	{
		mbl = charlen (text);
		if (mbl > len)
			goto bad_utf8;

		if (rcol > 0 && (isdigit (*text) || (*text == ',' && isdigit (text[1]) && !bgcol)))
		{
			if (text[1] != ',') rcol--;
			if (*text == ',')
			{
				rcol = 2;
				bgcol = 1;
			}
		} else
		{
			rcol = bgcol = 0;
			switch (*text)
			{
			case ATTR_COLOR:
				xtext_do_chunk (&c);
				rcol = 2;
				break;
			case ATTR_BEEP:
			case ATTR_RESET:
			case ATTR_REVERSE:
			case ATTR_BOLD:
			case ATTR_UNDERLINE:
			case ATTR_STRIKETHROUGH:
			case ATTR_ITALICS:
				xtext_do_chunk (&c);
				if (*text == ATTR_RESET)
					c.emph = 0;
				if (*text == ATTR_ITALICS)
					c.emph ^= EMPH_ITAL;
				if (*text == ATTR_BOLD)
					c.emph ^= EMPH_BOLD;
				break;
			case ATTR_HIDDEN:
				xtext_do_chunk (&c);
				c.emph ^= EMPH_HIDDEN;
				hidden = !hidden;
				break;
			default:
				if (strip_hidden == 2 || (!(hidden && strip_hidden)))
				{
					if (c.len1 == 0)
						c.off1 = text - text0;
					memcpy (new_str + i, text, mbl);
					i += mbl;
					c.len1 += mbl;
				}
			}
		}
		text += mbl;
		len -= mbl;
	}

bad_utf8:		/* Normal ending sequence, and give up if bad utf8 */
	xtext_do_chunk (&c);

	new_str[i] = 0;

	if (newlen != NULL)
		*newlen = i;

	if (slpp)
		*slpp = c.slp;
	else
		g_slist_free_full (c.slp, g_free);

	return new_str;
}

/* gives width of a string, excluding the mIRC codes */

static int
gtk_xtext_text_width_ent (GtkXText *xtext, textentry *ent)
{
	unsigned char *new_buf;
	GSList *slp0, *slp;
	int width;

	if (ent->slp)
	{
		g_slist_free_full (ent->slp, g_free);
		ent->slp = NULL;
	}

	new_buf = gtk_xtext_strip_color (ent->str, ent->str_len, xtext->scratch_buffer,
												NULL, &slp0, 2);

	width =  backend_get_text_width_slp (xtext, new_buf, slp0);
	ent->slp = slp0;

	for (slp = slp0; slp; slp = g_slist_next (slp))
	{
		offlen_t *meta;

		meta = slp->data;
		meta->width = backend_get_text_width_emph (xtext, ent->str + meta->off, meta->len, meta->emph);
	}
	return width;
}

static int
gtk_xtext_text_width (GtkXText *xtext, unsigned char *text, int len)
{
	unsigned char *new_buf;
	int new_len;
	GSList *slp;
	int width;

	new_buf = gtk_xtext_strip_color (text, len, xtext->scratch_buffer,
												&new_len, &slp, !xtext->ignore_hidden);

	width =  backend_get_text_width_slp (xtext, new_buf, slp);
	g_slist_free_full (slp, g_free);

	return width;
}

typedef struct
{
	GtkXText *xtext;
	textentry *ent;
	GSList *runs;
} XTextPrefixMeasure;

static int
gtk_xtext_prefix_raw_end (GSList *runs, int plain_end)
{
	int consumed = 0;
	if (plain_end <= 0)
		return 0;
	for (; runs; runs = runs->next)
	{
		offlen_t *run = runs->data;
		if (consumed + run->len >= plain_end)
			return run->off + plain_end - consumed;
		consumed += run->len;
	}
	return 0;
}

/* Only the widget's layout text is shortened. Selection, matching and
 * exporting map across the ellipsis to the original IRC text. */
static void
xtext_project_nickname (textentry *ent, int start, int length, int limit,
						gsize text_capacity)
{
	GSList *runs = NULL;
	unsigned char *plain;
	const char *cut;
	int end, ellipsis, delta;

	ent->nickname = NULL;
	if (limit <= 0 || length <= limit || start < 0 ||
		start > ent->str_len || length > ent->str_len - start)
		return;

	end = start + length;
	if (start <= ent->left_len && end > ent->left_len)
		return;
	plain = gtk_xtext_strip_color (ent->str + start, length, NULL, NULL, &runs, TRUE);
	cut = fabulor_display_name_cut ((const char *) plain, limit);
	ellipsis = cut ? start + gtk_xtext_prefix_raw_end (runs, (int) (cut - (char *) plain)) : start;
	g_free (plain);
	g_slist_free_full (runs, g_free);
	if (ellipsis <= start || ellipsis >= end)
		return;

	delta = ellipsis + XTEXT_NAME_ELLIPSIS_LEN - end;
	if ((gsize) (ent->str_len + delta) >= text_capacity)
		return;

	ent->nickname = g_malloc (sizeof (XTextNickname) + ent->str_len + 1);
	ent->nickname->nick_start = start;
	ent->nickname->ellipsis = ellipsis;
	ent->nickname->original_end = end;
	ent->nickname->original_length = ent->str_len;
	ent->nickname->limit = limit;
	memcpy (ent->nickname->original, ent->str, ent->str_len + 1);

	memmove (ent->str + ellipsis + XTEXT_NAME_ELLIPSIS_LEN, ent->str + end,
		ent->str_len - end + 1);
	memcpy (ent->str + ellipsis, FABULOR_NAME_ELLIPSIS, XTEXT_NAME_ELLIPSIS_LEN);
	ent->str_len += delta;
	if (end <= ent->left_len)
		ent->left_len += delta;
}

static gint
gtk_xtext_prefix_measure (gint plain_end, gpointer data)
{
	XTextPrefixMeasure *measure = data;
	return gtk_xtext_text_width (measure->xtext, measure->ent->str,
		gtk_xtext_prefix_raw_end (measure->runs, plain_end));
}

/* Measure complete graphemes, including the prefix's IRC emphasis. The
 * source stays untouched: clipping is a rendering and hit-test decision. */
static gboolean
gtk_xtext_prefix_geometry (GtkXText *xtext, textentry *ent, XTextPrefix *prefix)
{
	unsigned char *plain;
	GSList *runs = NULL;
	XTextPrefixMeasure measure;
	int plain_end;
	int budget;

	if (!xtext->auto_indent || ent->left_len <= 0)
		return FALSE;
	prefix->left = MARGIN + (xtext->buffer->time_stamp ? xtext->stamp_width : 0);
	if (ent->indent >= prefix->left)
		return FALSE;
	prefix->right = MAX (prefix->left, xtext->buffer->indent - xtext->space_width);
	budget = prefix->right - prefix->left;
	if (gtk_xtext_text_width (xtext, ent->str, ent->left_len) <= budget)
		return FALSE;
	prefix->visible_width = 0;
	prefix->visible_bytes = 0;
	prefix->ellipsis_width = backend_get_text_width_emph (xtext,
		(unsigned char *) "\342\200\246", 3, 0);
	plain = gtk_xtext_strip_color (ent->str, ent->left_len, NULL,
		NULL, &runs, !xtext->ignore_hidden);
	measure.xtext = xtext;
	measure.ent = ent;
	measure.runs = runs;
	plain_end = fabulor_xtext_fit_prefix ((char *) plain, budget,
		prefix->ellipsis_width, gtk_xtext_prefix_measure, &measure,
		&prefix->visible_width);
	prefix->visible_bytes = gtk_xtext_prefix_raw_end (runs, plain_end);
	/* Tooltip and click bounds cover the drawn name, not the column gap. */
	prefix->right = prefix->left + MIN (budget,
		prefix->visible_width + prefix->ellipsis_width);
	g_free (plain);
	g_slist_free_full (runs, g_free);
	return TRUE;
}

/* actually draw text to screen (one run with the same color/attribs) */

static int
gtk_xtext_render_flush (GtkXText * xtext, int x, int y, unsigned char *str,
							int len, int *emphasis, int str_width)
{
	int dofill;

	if (xtext->dont_render || len < 1 || xtext->hidden)
		return 0;

	if (str_width < 0)
		str_width = backend_get_text_width_emph (xtext, str, len, *emphasis);

	if (xtext->dont_render2)
		return str_width;

	/* roll-your-own clipping (avoiding XftDrawString is always good!) */
	if (x > xtext->clip_x2 || x + str_width < xtext->clip_x)
		return str_width;
	if (y - xtext->font->ascent > xtext->clip_y2 || (y - xtext->font->ascent) + xtext->fontsize < xtext->clip_y)
		return str_width;

	if (fabulor_xtext_decoration_hover_render_only (xtext->decoration))
	{
		if (!fabulor_xtext_decoration_hover_inside (xtext->decoration))
			return str_width;
		if (!fabulor_xtext_decoration_hover_clearing (xtext->decoration))
			goto dounder;
	}

	dofill = !fabulor_xtext_background_has_surface (xtext->background) ||
		xtext->backcolor;

	backend_draw_text_emph (xtext, dofill, x, y, str, len, str_width, *emphasis);

	if (xtext->strikethrough)
	{
		cairo_t *cr;
		int strike_y;

		fabulor_xtext_decoration_positions (y, xtext->font->ascent,
			xtext->fontsize, &strike_y, NULL);

		if (!xtext_begin_draw (xtext, &cr))
			return str_width;
		xtext_draw_line (xtext, cr, &xtext->fgc, x, strike_y, x + str_width - 1, strike_y);
		cairo_destroy (cr);
	}

	if (xtext->underline)
	{
dounder:
	{
		cairo_t *cr;
		int underline_y;

		fabulor_xtext_decoration_positions (y, xtext->font->ascent,
			xtext->fontsize, NULL, &underline_y);

		if (!xtext_begin_draw (xtext, &cr))
			return str_width;
		xtext_draw_line (xtext, cr, &xtext->fgc, x, underline_y, x + str_width - 1, underline_y);
		cairo_destroy (cr);
	}
	}

	return str_width;
}

static int
gtk_xtext_lookup_run_width (textentry *ent, GSList **slp_cache, int off, int len, int emphasis)
{
	GSList *lp;
	int emph = emphasis & (EMPH_ITAL | EMPH_BOLD);

	if (len < 1)
		return 0;

	lp = slp_cache ? *slp_cache : NULL;
	if (!lp)
		lp = ent->slp;

	while (lp)
	{
		offlen_t *meta = lp->data;

		if (meta->off < off)
		{
			lp = g_slist_next (lp);
			continue;
		}

		break;
	}

	if (slp_cache)
		*slp_cache = lp;

	if (lp)
	{
		offlen_t *meta = lp->data;

		if (meta->off == off && meta->len == len && (meta->emph & (EMPH_ITAL | EMPH_BOLD)) == emph)
			return meta->width;
	}

	return -1;
}

static void
gtk_xtext_reset (GtkXText * xtext, int mark, int attribs)
{
	if (attribs)
	{
		xtext->underline = FALSE;
		xtext->strikethrough = FALSE;
		xtext->hidden = FALSE;
	}
	if (!mark)
	{
		xtext->backcolor = FALSE;
		if (xtext->col_fore != XTEXT_FG)
			xtext_set_fg (xtext, XTEXT_FG);
		if (xtext->col_back != XTEXT_BG)
			xtext_set_bg (xtext, XTEXT_BG);
	}
	xtext->col_fore = XTEXT_FG;
	xtext->col_back = XTEXT_BG;
	xtext->parsing_color = FALSE;
	xtext->parsing_backcolor = FALSE;
	xtext->nc = 0;
}

/* render a single line, which WONT wrap, and parse mIRC colors */

#define RENDER_FLUSH x += gtk_xtext_render_flush (xtext, x, y, pstr, j, emphasis, gtk_xtext_lookup_run_width (ent, &slp_cache, pstr - ent->str, j, *emphasis))

static int
gtk_xtext_render_str (GtkXText * xtext, int y, textentry * ent,
							 unsigned char *str, int len, int win_width, int indent,
							 int line, int left_only, int *x_size_ret, int *emphasis)
{
	int i = 0, x = indent, j = 0;
	unsigned char *pstr = str;
	int col_num, tmp;
	int offset;
	int mark = FALSE;
	int ret = 1;
	int k;
	int srch_underline = FALSE;
	int srch_mark = FALSE;
	GSList *slp_cache = ent->slp;
	XTextPrefix prefix;
	gboolean clipped_prefix;

	fabulor_xtext_decoration_set_hover_inside (xtext->decoration, FALSE);

	offset = str - ent->str;
	/* Timestamp-copy paints temporarily replace ent->str but retain the
	 * message's left_len. Never measure that short stamp as a nick prefix. */
	clipped_prefix = !left_only && offset == 0 &&
		gtk_xtext_prefix_geometry (xtext, ent, &prefix);
	if (clipped_prefix)
	{
		x = indent = prefix.left;
		xtext->prefix_clip = TRUE;
		xtext->prefix_clip_left = prefix.left;
		xtext->prefix_clip_width = prefix.visible_width;
	}

	if (ent->mark_start != -1 &&
		 ent->mark_start <= i + offset && ent->mark_end > i + offset)
	{
		xtext_set_bg (xtext, XTEXT_MARK_BG);
		xtext_set_fg (xtext, XTEXT_MARK_FG);
		xtext->backcolor = TRUE;
		mark = TRUE;
	}
	if (fabulor_xtext_decoration_hover_contains (xtext->decoration, ent,
		i + offset))
	{
		if (!fabulor_xtext_decoration_hover_clearing (xtext->decoration))
		{
			xtext->underline = TRUE;
		}
		fabulor_xtext_decoration_set_hover_inside (xtext->decoration, TRUE);
	}

	if (!xtext->skip_border_fills && !xtext->dont_render)
	{
		/* draw background to the left of the text */
		if (str == ent->str && indent > MARGIN && xtext->buffer->time_stamp)
		{
			/* don't overwrite the timestamp */
			if (indent > xtext->stamp_width)
			{
				xtext_draw_bg (xtext, xtext->stamp_width, y - xtext->font->ascent,
									indent - xtext->stamp_width, xtext->fontsize);
			}
		} else
		{
			/* fill the indent area with background gc */
			if (indent >= xtext->clip_x)
			{
				xtext_draw_bg (xtext, 0, y - xtext->font->ascent,
									MIN (indent, xtext->clip_x2), xtext->fontsize);
			}
		}
	}

	if (xtext->jump_in_offset > 0 && offset < xtext->jump_in_offset)
		xtext->dont_render2 = TRUE;

	while (i < len)
	{

		if (fabulor_xtext_decoration_hover_starts (xtext->decoration, ent,
			i + offset))
		{
			RENDER_FLUSH;
			pstr += j;
			j = 0;
			if (!fabulor_xtext_decoration_hover_clearing (xtext->decoration))
			{
				xtext->underline = TRUE;
			}

			fabulor_xtext_decoration_set_hover_inside (xtext->decoration, TRUE);
		}

		if ((xtext->parsing_color && isdigit (str[i]) && xtext->nc < 2) ||
			 (xtext->parsing_color && str[i] == ',' && isdigit (str[i+1]) && xtext->nc < 3 && !xtext->parsing_backcolor))
		{
			pstr++;
			if (str[i] == ',')
			{
				xtext->parsing_backcolor = TRUE;
				if (xtext->nc)
				{
					xtext->num[xtext->nc] = 0;
					xtext->nc = 0;
					col_num = atoi (xtext->num);
					if (col_num == 99)	/* mIRC lameness */
						col_num = XTEXT_FG;
					else
					if (col_num > XTEXT_MAX_COLOR)
						col_num = col_num % XTEXT_MIRC_COLS;
					xtext->col_fore = col_num;
					if (!mark)
						xtext_set_fg (xtext, col_num);
				}
			} else
			{
				xtext->num[xtext->nc] = str[i];
				if (xtext->nc < 7)
					xtext->nc++;
			}
		} else
		{
			if (xtext->parsing_color)
			{
				xtext->parsing_color = FALSE;
				if (xtext->nc)
				{
					xtext->num[xtext->nc] = 0;
					xtext->nc = 0;
					col_num = atoi (xtext->num);
					if (xtext->parsing_backcolor)
					{
						if (col_num == 99)	/* mIRC lameness */
							col_num = XTEXT_BG;
						else
						if (col_num > XTEXT_MAX_COLOR)
							col_num = col_num % XTEXT_MIRC_COLS;
						if (col_num == XTEXT_BG)
							xtext->backcolor = FALSE;
						else
							xtext->backcolor = TRUE;
						if (!mark)
							xtext_set_bg (xtext, col_num);
						xtext->col_back = col_num;
					} else
					{
						if (col_num == 99)	/* mIRC lameness */
							col_num = XTEXT_FG;
						else
						if (col_num > XTEXT_MAX_COLOR)
							col_num = col_num % XTEXT_MIRC_COLS;
						if (!mark)
							xtext_set_fg (xtext, col_num);
						xtext->col_fore = col_num;
					}
					xtext->parsing_backcolor = FALSE;
				} else
				{
					/* got a \003<non-digit>... i.e. reset colors */
					RENDER_FLUSH;
					pstr += j;
					j = 0;
					gtk_xtext_reset (xtext, mark, FALSE);
				}
			}

			if (!left_only && !mark &&
				 (k = fabulor_xtext_search_match (ent->marks,
					xtext->buffer->curmark, offset + i)))
			{
				RENDER_FLUSH;
				pstr += j;
				j = 0;
				if (!(xtext->buffer->search_flags & highlight))
				{
					if (k & FABULOR_XTEXT_MATCH_CURRENT)
					{
						xtext_set_bg (xtext, XTEXT_MARK_BG);
						xtext_set_fg (xtext, XTEXT_MARK_FG);
						xtext->backcolor = TRUE;
						srch_mark = TRUE;
					} else
					{
						xtext_set_bg (xtext, xtext->col_back);
						xtext_set_fg (xtext, xtext->col_fore);
						xtext->backcolor = (xtext->col_back != XTEXT_BG)? TRUE: FALSE;
						srch_mark = FALSE;
					}
				}
				else
				{
					xtext->underline =
						(k & FABULOR_XTEXT_MATCH_CURRENT) ? TRUE : FALSE;
					if (k & (FABULOR_XTEXT_MATCH_START |
						FABULOR_XTEXT_MATCH_MID))
					{
						xtext_set_bg (xtext, XTEXT_MARK_BG);
						xtext_set_fg (xtext, XTEXT_MARK_FG);
						xtext->backcolor = TRUE;
						srch_mark = TRUE;
					}
					if (k & FABULOR_XTEXT_MATCH_END)
					{
						xtext_set_bg (xtext, xtext->col_back);
						xtext_set_fg (xtext, xtext->col_fore);
						xtext->backcolor = (xtext->col_back != XTEXT_BG)? TRUE: FALSE;
						srch_mark = FALSE;
						xtext->underline = FALSE;
					}
					srch_underline = xtext->underline;
				}
			}

			switch (str[i])
			{
			case '\n':
			/*case ATTR_BEEP:*/
				break;
			case ATTR_REVERSE:
				RENDER_FLUSH;
				pstr += j + 1;
				j = 0;
				tmp = xtext->col_fore;
				xtext->col_fore = xtext->col_back;
				xtext->col_back = tmp;
				if (!mark)
				{
					xtext_set_fg (xtext, xtext->col_fore);
					xtext_set_bg (xtext, xtext->col_back);
				}
				if (xtext->col_back != XTEXT_BG)
					xtext->backcolor = TRUE;
				else
					xtext->backcolor = FALSE;
				break;
			case ATTR_BOLD:
				RENDER_FLUSH;
				*emphasis ^= EMPH_BOLD;
				pstr += j + 1;
				j = 0;
				break;
			case ATTR_UNDERLINE:
				RENDER_FLUSH;
				xtext->underline = !xtext->underline;
				pstr += j + 1;
				j = 0;
				break;
			case ATTR_STRIKETHROUGH:
				RENDER_FLUSH;
				xtext->strikethrough = !xtext->strikethrough;
				pstr += j + 1;
				j = 0;
				break;
			case ATTR_ITALICS:
				RENDER_FLUSH;
				*emphasis ^= EMPH_ITAL;
				pstr += j + 1;
				j = 0;
				break;
			case ATTR_HIDDEN:
				RENDER_FLUSH;
				xtext->hidden = (!xtext->hidden) & (!xtext->ignore_hidden);
				pstr += j + 1;
				j = 0;
				break;
			case ATTR_RESET:
				RENDER_FLUSH;
				*emphasis = 0;
				pstr += j + 1;
				j = 0;
				gtk_xtext_reset (xtext, mark,
					!fabulor_xtext_decoration_hover_inside (xtext->decoration));
				break;
			case ATTR_COLOR:
				RENDER_FLUSH;
				xtext->parsing_color = TRUE;
				pstr += j + 1;
				j = 0;
				break;
			default:
				tmp = charlen (str + i);
				/* invalid utf8 safe guard */
				if (tmp + i > len)
					tmp = len - i;
				j += tmp;	/* move to the next utf8 char */
			}
		}
		i += charlen (str + i);	/* move to the next utf8 char */
		/* invalid utf8 safe guard */
		if (i > len)
			i = len;

		/* Separate the left part, the space and the right part
		   into separate runs, and reset bidi state inbetween.
		   Perform this only on the first line of the message.
                */
		if (offset == 0)
		{
			/* we've reached the end of the left part? */
			if ((pstr-str)+j == ent->left_len)
			{
				RENDER_FLUSH;
				if (clipped_prefix)
				{
					xtext->prefix_clip_width = prefix.right - prefix.left;
					if (!xtext->dont_render && !xtext->dont_render2)
					{
						backend_draw_text_emph (xtext, xtext->backcolor,
							prefix.left + prefix.visible_width, y,
							"\342\200\246", 3, prefix.ellipsis_width, 0);
					}
					xtext->prefix_clip = FALSE;
					x = xtext->buffer->indent - xtext->space_width;
				}
				pstr += j;
				j = 0;
			}
			else if ((pstr-str)+j == ent->left_len+1)
			{
				RENDER_FLUSH;
				pstr += j;
				j = 0;
			}
		}

		/* have we been told to stop rendering at this point? */
		if (xtext->jump_out_offset > 0 && xtext->jump_out_offset <= (i + offset))
		{
			gtk_xtext_render_flush (xtext, x, y, pstr, j, emphasis,
				gtk_xtext_lookup_run_width (ent, &slp_cache, pstr - ent->str, j, *emphasis));
			ret = 0;	/* skip the rest of the lines, we're done. */
			j = 0;
			break;
		}

		if (xtext->jump_in_offset > 0 && xtext->jump_in_offset == (i + offset))
		{
			RENDER_FLUSH;
			pstr += j;
			j = 0;
			xtext->dont_render2 = FALSE;
		}

		if (fabulor_xtext_decoration_hover_ends (xtext->decoration, ent,
			i + offset))
		{
			RENDER_FLUSH;
			pstr += j;
			j = 0;
			xtext->underline = FALSE;
			fabulor_xtext_decoration_set_hover_inside (xtext->decoration,
				FALSE);
			if (fabulor_xtext_decoration_hover_render_only (
				xtext->decoration))
			{
				/* stop drawing this ent */
				ret = 0;
				break;
			}
		}

		if (!mark && ent->mark_start == (i + offset))
		{
			RENDER_FLUSH;
			pstr += j;
			j = 0;
			xtext_set_bg (xtext, XTEXT_MARK_BG);
			xtext_set_fg (xtext, XTEXT_MARK_FG);
			xtext->backcolor = TRUE;
			if (srch_underline)
			{
				xtext->underline = FALSE;
				srch_underline = FALSE;
			}
			mark = TRUE;
		}

		if (mark && ent->mark_end == (i + offset))
		{
			RENDER_FLUSH;
			pstr += j;
			j = 0;
			xtext_set_bg (xtext, xtext->col_back);
			xtext_set_fg (xtext, xtext->col_fore);
			if (xtext->col_back != XTEXT_BG)
				xtext->backcolor = TRUE;
			else
				xtext->backcolor = FALSE;
			mark = FALSE;
		}

	}

	if (j)
		RENDER_FLUSH;
	xtext->prefix_clip = FALSE;

	if (mark || srch_mark)
	{
		xtext_set_bg (xtext, xtext->col_back);
		xtext_set_fg (xtext, xtext->col_fore);
		if (xtext->col_back != XTEXT_BG)
			xtext->backcolor = TRUE;
		else
			xtext->backcolor = FALSE;
	}

	/* draw background to the right of the text */
	if (!left_only && !xtext->dont_render)
	{
		/* draw separator now so it doesn't appear to flicker */
		gtk_xtext_draw_sep (xtext, y - xtext->font->ascent);
		if (!xtext->skip_border_fills && xtext->clip_x2 >= x)
		{
			int xx = MAX (x, xtext->clip_x);

			xtext_draw_bg (xtext,
								xx,	/* x */
								y - xtext->font->ascent, /* y */
				MIN (xtext->clip_x2 - xx, (win_width + MARGIN) - xx), /* width */
								xtext->fontsize);		/* height */
		}
	}

	xtext->dont_render2 = FALSE;

	/* return how much we drew in the x direction */
	if (x_size_ret)
		*x_size_ret = x - indent;

	return ret;
}

/* walk through str until this line doesn't fit anymore */

static int
find_next_wrap (GtkXText * xtext, textentry * ent, unsigned char *str,
					 int win_width, int indent)
{
	unsigned char *last_space = str;
	unsigned char *orig_str = str;
	int str_width = indent;
	int rcol = 0, bgcol = 0;
	int hidden = FALSE;
	int mbl;
	int char_width;
	int ret;
	int limit_offset = 0;
	int emphasis = 0;
	GSList *lp;

	/* single liners */
	if (win_width >= ent->str_width + ent->indent)
		return ent->str_len;

	/* it does happen! */
	if (win_width < 1)
	{
		ret = ent->str_len - (str - ent->str);
		goto done;
	}

	/* Find emphasis value for the offset that is the first byte of our string */
	for (lp = ent->slp; lp; lp = g_slist_next (lp))
	{
		offlen_t *meta = lp->data;
		unsigned char *start, *end;

		start = ent->str + meta->off;
		end = start + meta->len;
		if (str >= start && str < end)
		{
			emphasis = meta->emph;
			break;
		}
	}

	while (1)
	{
		if (rcol > 0 && (isdigit (*str) || (*str == ',' && isdigit (str[1]) && !bgcol)))
		{
			if (str[1] != ',') rcol--;
			if (*str == ',')
			{
				rcol = 2;
				bgcol = 1;
			}
			limit_offset++;
			str++;
		} else
		{
			rcol = bgcol = 0;
			switch (*str)
			{
			case ATTR_COLOR:
				rcol = 2;
			case ATTR_BEEP:
			case ATTR_RESET:
			case ATTR_REVERSE:
			case ATTR_BOLD:
			case ATTR_UNDERLINE:
			case ATTR_STRIKETHROUGH:
			case ATTR_ITALICS:
				if (*str == ATTR_RESET)
					emphasis = 0;
				if (*str == ATTR_ITALICS)
					emphasis ^= EMPH_ITAL;
				if (*str == ATTR_BOLD)
					emphasis ^= EMPH_BOLD;
				limit_offset++;
				str++;
				break;
			case ATTR_HIDDEN:
				if (xtext->ignore_hidden)
					goto def;
				hidden = !hidden;
				limit_offset++;
				str++;
				break;
			default:
			def:
				{
					GdkPixbuf *pixbuf;
					if (xtext_emoji_flag_at (xtext, (const char *) str,
					                         ent->str + ent->str_len - str,
					                         &mbl, &pixbuf))
						char_width = xtext_emoji_flag_width (xtext, pixbuf);
					else
					{
						mbl = charlen (str);
						char_width = backend_get_text_width_emph (xtext, str, mbl, emphasis);
					}
				}
				/* A prefix never wraps or consumes message-column space. */
				if (orig_str == ent->str && xtext->auto_indent &&
					ent->left_len >= 0 && str - ent->str <= ent->left_len)
					str_width = xtext->buffer->indent;
				else if (!hidden)
					str_width += char_width;
				if (str_width > win_width)
				{
					if (xtext->wordwrap)
					{
						if (str - last_space > WORDWRAP_LIMIT + limit_offset)
							ret = str - orig_str; /* fall back to character wrap */
						else
						{
							if (*last_space == ' ')
								last_space++;
							ret = last_space - orig_str;
							if (ret == 0) /* fall back to character wrap */
								ret = str - orig_str;
						}
						goto done;
					}
					ret = str - orig_str;
					goto done;
				}

				/* keep a record of the last space, for wordwrapping */
				if (is_del (*str))
				{
					last_space = str;
					limit_offset = 0;
				}

				/* progress to the next char */
				str += mbl;

			}
		}

		if (str >= ent->str + ent->str_len)
		{
			ret = str - orig_str;
			goto done;
		}
	}

done:

	/* must make progress */
	if (ret < 1)
		ret = 1;

	return ret;
}

/* find the offset, in bytes, that wrap number 'line' starts at */

static int
gtk_xtext_find_subline (GtkXText *xtext, textentry *ent, int line)
{
	int rlen = 0;

	if (line > 0)
	{
		rlen = GPOINTER_TO_UINT (g_slist_nth_data (ent->sublines, line - 1));
		if (rlen == 0)
			rlen = ent->str_len;
	}
	return rlen;
}

/* horrible hack for drawing time stamps */

static void
gtk_xtext_render_stamp (GtkXText * xtext, textentry * ent,
								char *text, int len, int line, int win_width)
{
	textentry tmp_ent;
	int jo, ji;
	int xsize, y, emphasis;

	/* trashing ent here, so make a backup first */
	memcpy (&tmp_ent, ent, sizeof (tmp_ent));
	jo = xtext->jump_out_offset;	/* back these up */
	ji = xtext->jump_in_offset;
	xtext->jump_out_offset = 0;
	xtext->jump_in_offset = 0;
	fabulor_xtext_decoration_suspend_hover (xtext->decoration);
	emphasis = 0;

	if (xtext->mark_stamp)
	{
		/* if this line is marked, mark this stamp too */
		if (ent->mark_start == 0)	
		{
			ent->mark_start = 0;
			ent->mark_end = len;
		}
		else
		{
			ent->mark_start = -1;
			ent->mark_end = -1;
		}
		ent->str = text;
	}

	y = (xtext->fontsize * line) + xtext->font->ascent - xtext->pixel_offset;
	gtk_xtext_render_str (xtext, y, ent, text, len,
								 win_width, 2, line, TRUE, &xsize, &emphasis);

	/* restore everything back to how it was */
	memcpy (ent, &tmp_ent, sizeof (tmp_ent));
	xtext->jump_out_offset = jo;
	xtext->jump_in_offset = ji;
	fabulor_xtext_decoration_resume_hover (xtext->decoration);

	/* with a non-fixed-width font, sometimes we don't draw enough
		background i.e. when this stamp is shorter than xtext->stamp_width */
	xsize += MARGIN;
	if (xsize < xtext->stamp_width)
	{
		y -= xtext->font->ascent;
		xtext_draw_bg (xtext,
							xsize,	/* x */
							y,			/* y */
							xtext->stamp_width - xsize,	/* width */
							xtext->fontsize					/* height */);
	}
}

/* render a single line, which may wrap to more lines */

static int
gtk_xtext_render_line (GtkXText * xtext, textentry * ent, int line,
							  int lines_max, int subline, int win_width)
{
	unsigned char *str;
	int indent, taken, entline, len, y, start_subline;
	int emphasis = 0;

	entline = taken = 0;
	str = ent->str;
	indent = ent->indent;
	start_subline = subline;

	/* draw each line one by one */
	do
	{
		if (entline > 0)
			len = GPOINTER_TO_INT (g_slist_nth_data (ent->sublines, entline)) - GPOINTER_TO_INT (g_slist_nth_data (ent->sublines, entline - 1));
		else
			len = GPOINTER_TO_INT (g_slist_nth_data (ent->sublines, entline));

		entline++;

		y = (xtext->fontsize * line) + xtext->font->ascent - xtext->pixel_offset;
		if (!subline)
		{
			int bg_x;
			int bg_w;

			if (!xtext->dont_render)
			{
				bg_x = MAX (0, xtext->clip_x);
				bg_w = MIN (win_width + MARGIN, xtext->clip_x2) - bg_x;
				if (bg_w > 0)
					xtext_draw_bg (xtext, bg_x, y - xtext->font->ascent, bg_w, xtext->fontsize);
			}

			if (entline == 1 && xtext->auto_indent && xtext->buffer->time_stamp &&
				 (!xtext->skip_stamp || xtext->mark_stamp || xtext->force_stamp))
			{
				char *time_str;
				int stamp_len;

				stamp_len = xtext_get_stamp_str (ent->stamp, &time_str);
				gtk_xtext_render_stamp (xtext, ent, time_str, stamp_len, line, win_width);
				g_free (time_str);
			}

			if (!gtk_xtext_render_str (xtext, y, ent, str, len, win_width,
												indent, line, FALSE, NULL, &emphasis))
			{
				/* small optimization */
				gtk_xtext_draw_marker (xtext, ent, y - xtext->fontsize * (taken + start_subline + 1));
				return ent->subline_count - subline;
			}
		} else
		{
			xtext->dont_render = TRUE;
			gtk_xtext_render_str (xtext, y, ent, str, len, win_width,
										 indent, line, FALSE, NULL, &emphasis);
			xtext->dont_render = FALSE;
			subline--;
			line--;
			taken--;
		}

		indent = xtext->buffer->indent;
		line++;
		taken++;
		str += len;

		if (line >= lines_max)
			break;

	}
	while (str < ent->str + ent->str_len);

	gtk_xtext_draw_marker (xtext, ent, y - xtext->fontsize * (taken + start_subline));

	return taken;
}

void
gtk_xtext_set_palette (GtkXText * xtext, const XTextColor *palette)
{
	int i;

	for (i = (XTEXT_COLS-1); i >= 0; i--)
	{
		xtext->palette[i] = palette[i];
	}

	if (gtk_widget_get_realized (GTK_WIDGET(xtext)))
	{
		xtext_set_fg (xtext, XTEXT_FG);
		xtext_set_bg (xtext, XTEXT_BG);

		xtext->marker_gc = xtext->palette[XTEXT_MARKER];
	}
	xtext->col_fore = XTEXT_FG;
	xtext->col_back = XTEXT_BG;
}

static void
gtk_xtext_fix_indent (xtext_buffer *buf)
{
	int j;
	gboolean bounded = buf->xtext->auto_indent &&
		buf->indent <= buf->xtext->max_auto_indent;
	if (buf->xtext->auto_indent && buf->indent)
		buf->indent = MAX (buf->indent, MARGIN +
			(buf->time_stamp ? buf->xtext->stamp_width : 0) +
			2 * buf->xtext->space_width);

	/* make indent a multiple of the space width */
	if (buf->indent && buf->xtext->space_width)
	{
		j = 0;
		while (j < buf->indent)
		{
			j += buf->xtext->space_width;
		}
		buf->indent = j;
	}
	if (bounded && buf->indent)
		buf->indent = fabulor_xtext_auto_indent (buf->indent, MARGIN +
			(buf->time_stamp ? buf->xtext->stamp_width : 0) +
			2 * buf->xtext->space_width, buf->xtext->max_auto_indent,
			buf->xtext->space_width);

	dontscroll (buf);	/* force scrolling off */
}

static void
gtk_xtext_recalc_widths (xtext_buffer *buf, int do_str_width)
{
	textentry *ent;
	int prefix_width;

	/* since we have a new font, we have to recalc the text widths */
	ent = buf->text_first;
	while (ent)
	{
		if (do_str_width)
		{
			ent->str_width = gtk_xtext_text_width_ent (buf->xtext, ent);
		}
		if (ent->left_len != -1)
		{
			prefix_width = gtk_xtext_text_width (buf->xtext, ent->str,
												 ent->left_len + 1);
			ent->indent =
				(buf->indent - prefix_width);
		}
		ent = ent->next;
	}

	gtk_xtext_calc_lines (buf, FALSE);
}

int
gtk_xtext_set_font (GtkXText *xtext, char *name)
{

	if (xtext->font)
		backend_font_close (xtext);

	/* realize now, so that font_open has a XDisplay */
	gtk_widget_realize (GTK_WIDGET (xtext));

	backend_font_open (xtext, name);
	if (xtext->font == NULL)
		return FALSE;

	{
		char *time_str;
		int stamp_size = xtext_get_stamp_str (time(0), &time_str);
		xtext->stamp_width =
			gtk_xtext_text_width (xtext, time_str, stamp_size) + MARGIN;
		g_free (time_str);
	}

	gtk_xtext_fix_indent (xtext->buffer);

	if (gtk_widget_get_realized (GTK_WIDGET(xtext)))
		gtk_xtext_recalc_widths (xtext->buffer, TRUE);

	return TRUE;
}

void
gtk_xtext_set_background (GtkXText * xtext, cairo_surface_t *surface)
{
	dontscroll (xtext->buffer);
	fabulor_xtext_background_set_surface (xtext->background, surface);

	if (surface && gtk_widget_get_realized (GTK_WIDGET(xtext)))
	{
		xtext->ts_x = xtext->ts_y = 0;
	}
}

void
gtk_xtext_save (GtkXText * xtext, int fh)
{
	textentry *ent;
	int newlen;
	char *buf;

	ent = xtext->buffer->text_first;
	while (ent)
	{
		buf = gtk_xtext_strip_color (xtext_entry_original (ent),
			xtext_entry_original_length (ent), NULL,
											  &newlen, NULL, FALSE);
		write (fh, buf, newlen);
		write (fh, "\n", 1);
		g_free (buf);
		ent = ent->next;
	}
}

/* count how many lines 'ent' will take (with wraps) */

static int
gtk_xtext_lines_taken (xtext_buffer *buf, textentry * ent)
{
	unsigned char *str;
	int indent, len;
	int win_width;

	g_slist_free (ent->sublines);
	ent->sublines = NULL;
	ent->subline_count = 0;
	win_width = buf->window_width - MARGIN;

	if (win_width >= ent->indent + ent->str_width)
	{
		ent->sublines = g_slist_append (ent->sublines, GINT_TO_POINTER (ent->str_len));
		ent->subline_count = 1;
		return ent->subline_count;
	}

	indent = ent->indent;
	str = ent->str;

	do
	{
		len = find_next_wrap (buf->xtext, ent, str, win_width, indent);
		ent->sublines = g_slist_append (ent->sublines, GINT_TO_POINTER (str + len - ent->str));
		indent = buf->indent;
		str += len;
	}
	while (str < ent->str + ent->str_len);

	ent->subline_count = g_slist_length (ent->sublines);
	return ent->subline_count;
}

/* Calculate number of actual lines (with wraps), to set adj->lower. *
 * This should only be called when the window resizes.               */

static void
gtk_xtext_calc_lines (xtext_buffer *buf, int fire_signal)
{
	textentry *ent;
	FabulorXTextGeometry geometry;
	int width;
	int height;
	int lines;

	if (!fabulor_xtext_geometry_from_widget (GTK_WIDGET (buf->xtext), &geometry))
		return;
	height = geometry.height;
	width = geometry.width;
	width -= MARGIN;

	if (width < 30 || height < buf->xtext->fontsize || width < buf->indent + 30)
		return;

	lines = 0;
	ent = buf->text_first;
	while (ent)
	{
		lines += gtk_xtext_lines_taken (buf, ent);
		ent = ent->next;
	}

	buf->pagetop_ent = NULL;
	buf->num_lines = lines;
	gtk_xtext_adjustment_set (buf, fire_signal);
}

/* find the n-th line in the linked list, this includes wrap calculations */

static textentry *
gtk_xtext_nth (GtkXText *xtext, int line, int *subline)
{
	int lines = 0;
	textentry *ent;

	ent = xtext->buffer->text_first;

	/* -- optimization -- try to make a short-cut using the pagetop ent */
	if (xtext->buffer->pagetop_ent)
	{
		if (line == xtext->buffer->pagetop_line)
		{
			*subline = xtext->buffer->pagetop_subline;
			return xtext->buffer->pagetop_ent;
		}
		if (line > xtext->buffer->pagetop_line)
		{
			/* lets start from the pagetop instead of the absolute beginning */
			ent = xtext->buffer->pagetop_ent;
			lines = xtext->buffer->pagetop_line - xtext->buffer->pagetop_subline;
		}
		else if (line > xtext->buffer->pagetop_line - line)
		{
			/* move backwards from pagetop */
			ent = xtext->buffer->pagetop_ent;
			lines = xtext->buffer->pagetop_line - xtext->buffer->pagetop_subline;
			while (1)
			{
				if (lines <= line)
				{
					*subline = line - lines;
					return ent;
				}
				ent = ent->prev;
				if (!ent)
					break;
				lines -= ent->subline_count;
			}
			return NULL;
		}
	}
	/* -- end of optimization -- */

	while (ent)
	{
		lines += ent->subline_count;
		if (lines > line)
		{
			*subline = ent->subline_count - (lines - line);
			return ent;
		}
		ent = ent->next;
	}
	return NULL;
}

/* render enta (or an inclusive range enta->entb) */

static int
gtk_xtext_render_ents (GtkXText * xtext, textentry * enta, textentry * entb)
{
	/* Event handlers without an active render context must request a frame. */
	if (!fabulor_xtext_render_target_has_active_context (xtext->render_target))
	{
		GtkWidget *w = GTK_WIDGET (xtext);
		if (gtk_widget_get_realized (w))
			gtk_widget_queue_draw (w);
		return 0;
	}

	textentry *ent, *orig_ent, *tmp_ent;
	FabulorXTextGeometry geometry;
	int line;
	int lines_max;
	int width;
	int height;
	int subline;
	int drawing = FALSE;

	if (xtext->buffer->indent < MARGIN)
		xtext->buffer->indent = MARGIN;	  /* 2 pixels is our left margin */

	if (!fabulor_xtext_geometry_from_widget (GTK_WIDGET (xtext), &geometry))
		return 0;
	height = geometry.height;
	width = geometry.width;
	width -= MARGIN;

	if (width < 32 || height < xtext->fontsize || width < xtext->buffer->indent + 30)
		return 0;

	lines_max = ((height + xtext->pixel_offset) / xtext->fontsize) + 1;
	line = 0;
	orig_ent = xtext->buffer->pagetop_ent;
	subline = xtext->buffer->pagetop_subline;

	/* used before a complete page is in buffer */
	if (orig_ent == NULL)
		orig_ent = xtext->buffer->text_first;

	/* check if enta is before the start of this page */
	if (entb)
	{
		tmp_ent = orig_ent;
		while (tmp_ent)
		{
			if (tmp_ent == enta)
				break;
			if (tmp_ent == entb)
			{
				drawing = TRUE;
				break;
			}
			tmp_ent = tmp_ent->next;
		}
	}

	ent = orig_ent;
	while (ent)
	{
		if (entb && ent == enta)
			drawing = TRUE;

		if (drawing || ent == entb || ent == enta)
		{
			gtk_xtext_reset (xtext, FALSE, TRUE);
			line += gtk_xtext_render_line (xtext, ent, line, lines_max,
													 subline, width);
			subline = 0;
			xtext->jump_in_offset = 0;	/* jump_in_offset only for the 1st */
		} else
		{
			if (ent == orig_ent)
			{
				line -= subline;
				subline = 0;
			}
			line += ent->subline_count;
		}

		if (ent == entb)
			break;

		if (line >= lines_max)
			break;

		ent = ent->next;
	}

	/* space below last line */
	return (xtext->fontsize * line) - xtext->pixel_offset;
}

/* render a whole page/window, starting from 'startline' */

static void
gtk_xtext_render_page (GtkXText * xtext)
{
	/* Without an active render context, defer work to the normal paint cycle. */
	if (!fabulor_xtext_render_target_has_active_context (xtext->render_target))
	{
		GtkWidget *w = GTK_WIDGET (xtext);
		if (gtk_widget_get_realized (w))
			gtk_widget_queue_draw (w);
		return;
	}

	textentry *ent;
	FabulorXTextGeometry geometry;
	int line;
	int lines_max;
	int width;
	int height;
	int subline;
	gdouble adj_value = xtext_adj_get_value (xtext->adj);
	gdouble adj_page_size = xtext_adj_get_page_size (xtext->adj);
	int startline = adj_value;
	int pos, overlap;

	if(!gtk_widget_get_realized(GTK_WIDGET(xtext)))
	  return;

	if (xtext->buffer->indent < MARGIN)
		xtext->buffer->indent = MARGIN;	  /* 2 pixels is our left margin */

	if (!fabulor_xtext_geometry_from_widget (GTK_WIDGET (xtext), &geometry))
		return;
	width = geometry.width;
	height = geometry.height;

	if (width < 34 || height < xtext->fontsize || width < xtext->buffer->indent + 32)
		return;

	xtext->pixel_offset = (adj_value - startline) *
		xtext->fontsize;

	subline = line = 0;
	ent = xtext->buffer->text_first;

	if (startline > 0)
		ent = gtk_xtext_nth (xtext, startline, &subline);

	xtext->buffer->pagetop_ent = ent;
	xtext->buffer->pagetop_subline = subline;
	xtext->buffer->pagetop_line = startline;

	if (xtext->buffer->num_lines <= adj_page_size)
		dontscroll (xtext->buffer);

	pos = adj_value * xtext->fontsize;
	overlap = xtext->buffer->last_pixel_pos - pos;
	xtext->buffer->last_pixel_pos = pos;

	{
		FabulorXTextScrollCopy copy;
		gboolean native_capture = FALSE;

		if (fabulor_xtext_scroll_copy_plan (overlap, height,
			xtext->fontsize, xtext->font->descent, native_capture, &copy))
		{
		}
	}

	width -= MARGIN;
	lines_max = ((height + xtext->pixel_offset) / xtext->fontsize) + 1;

	while (ent)
	{
		gtk_xtext_reset (xtext, FALSE, TRUE);
		line += gtk_xtext_render_line (xtext, ent, line, lines_max,
												 subline, width);
		subline = 0;

		if (line >= lines_max)
			break;

		ent = ent->next;
	}

	line = (xtext->fontsize * line) - xtext->pixel_offset;
	/* fill any space below the last line with our background GC */
	xtext_draw_bg (xtext, 0, line, width + MARGIN, height - line);

	/* draw the separator line */
	gtk_xtext_draw_sep (xtext, -1);
}

void
gtk_xtext_refresh (GtkXText * xtext)
{
	if (gtk_widget_get_realized (GTK_WIDGET (xtext)))
	{
		gtk_xtext_render_page (xtext);
	}
}

static int
gtk_xtext_kill_ent (xtext_buffer *buffer, textentry *ent)
{
	int visible;

	/* Set visible to TRUE if this is the current buffer */
	/* and this ent shows up on the screen now */
	visible = buffer->xtext->buffer == buffer &&
				 gtk_xtext_check_ent_visibility (buffer->xtext, ent, 0);

	if (ent == buffer->pagetop_ent)
		buffer->pagetop_ent = NULL;

	if (ent == buffer->last_ent_start)
	{
		buffer->last_ent_start = ent->next;
		buffer->last_offset_start = 0;
	}

	if (ent == buffer->last_ent_end)
	{
		buffer->last_ent_start = NULL;
		buffer->last_ent_end = NULL;
	}

	if (buffer->marker_pos == ent)
	{
		/* Allow for "Marker line reset because exceeded scrollback limit. to appear. */
		buffer->marker_pos = ent->next;
		buffer->marker_state = MARKER_RESET_BY_KILL;
	}

	if (ent->marks)
	{
		gtk_xtext_search_textentry_del (buffer, ent);
	}

	g_slist_free_full (ent->slp, g_free);
	g_slist_free (ent->sublines);
	ent->sublines = NULL;
	ent->subline_count = 0;

	g_free (ent->nickname);
	g_free (ent);
	return visible;
}

/* remove the topline from the list */

static gboolean
gtk_xtext_remove_top_internal (xtext_buffer *buffer, gboolean schedule_render)
{
	textentry *ent;
	gboolean visible;

	ent = buffer->text_first;
	if (!ent)
		return FALSE;
	buffer->num_lines -= ent->subline_count;
	buffer->pagetop_line -= ent->subline_count;
	buffer->last_pixel_pos -= (ent->subline_count * buffer->xtext->fontsize);
	buffer->text_first = ent->next;
	if (buffer->text_first)
		buffer->text_first->prev = NULL;
	else
		buffer->text_last = NULL;

	buffer->old_value -= ent->subline_count;
	if (buffer->xtext->buffer == buffer)	/* is it the current buffer? */
	{
		xtext_adj_set_value (buffer->xtext->adj,
			xtext_adj_get_value (buffer->xtext->adj) -
			ent->subline_count);
		buffer->xtext->select_start_adj -= ent->subline_count;
	}

	visible = gtk_xtext_kill_ent (buffer, ent);
	if (visible && schedule_render)
	{
		if (!buffer->xtext->add_io_tag)
		{
			/* remove scrolling events */
			if (buffer->xtext->io_tag)
			{
				g_source_remove (buffer->xtext->io_tag);
				buffer->xtext->io_tag = 0;
			}
			buffer->xtext->force_render = TRUE;
			buffer->xtext->add_io_tag = g_timeout_add (REFRESH_TIMEOUT * 2,
														(GSourceFunc)
														gtk_xtext_render_page_timeout,
														buffer->xtext);
		}
	}

	return visible;
}

static void
gtk_xtext_remove_top (xtext_buffer *buffer)
{
	gtk_xtext_remove_top_internal (buffer, TRUE);
}

static void
gtk_xtext_remove_bottom (xtext_buffer *buffer)
{
	textentry *ent;

	ent = buffer->text_last;
	if (!ent)
		return;
	buffer->num_lines -= ent->subline_count;
	buffer->text_last = ent->prev;
	if (buffer->text_last)
		buffer->text_last->next = NULL;
	else
		buffer->text_first = NULL;

	if (gtk_xtext_kill_ent (buffer, ent))
	{
		if (!buffer->xtext->add_io_tag)
		{
			/* remove scrolling events */
			if (buffer->xtext->io_tag)
			{
				g_source_remove (buffer->xtext->io_tag);
				buffer->xtext->io_tag = 0;
			}
			buffer->xtext->force_render = TRUE;
			buffer->xtext->add_io_tag = g_timeout_add (REFRESH_TIMEOUT * 2,
														(GSourceFunc)
														gtk_xtext_render_page_timeout,
														buffer->xtext);
		}
	}
}

/* If lines=0 => clear all */

void
gtk_xtext_clear (xtext_buffer *buf, int lines)
{
	textentry *next;
	int marker_reset = FALSE;

	if (lines != 0)
	{
		if (lines < 0)
		{
			/* delete lines from bottom */
			lines *= -1;
			while (lines && buf->text_last)
			{
				if (buf->text_last == buf->marker_pos)
					marker_reset = TRUE;
				gtk_xtext_remove_bottom (buf);
				lines--;
			}
		}
		else
		{
			/* delete lines from top */
			while (lines && buf->text_first)
			{
				if (buf->text_first == buf->marker_pos)
					marker_reset = TRUE;
				gtk_xtext_remove_top (buf);
				lines--;
			}
		}
	}
	else
	{
		/* delete all */
		if (buf->search_found)
			gtk_xtext_search_fini (buf);
		if (buf->xtext->auto_indent)
			buf->indent = MARGIN;
		buf->scrollbar_down = TRUE;
		buf->last_ent_start = NULL;
		buf->last_ent_end = NULL;
		buf->marker_pos = NULL;
		if (buf->text_first)
			marker_reset = TRUE;
		dontscroll (buf);

		while (buf->text_first)
		{
			next = buf->text_first->next;
			g_free (buf->text_first->nickname);
			g_free (buf->text_first);
			buf->text_first = next;
		}
		buf->text_last = NULL;
	}

	if (buf->xtext->buffer == buf)
	{
		gtk_xtext_calc_lines (buf, TRUE);
		gtk_xtext_refresh (buf->xtext);
	} else
	{
		gtk_xtext_calc_lines (buf, FALSE);
	}

	if (marker_reset)
		buf->marker_state = MARKER_RESET_BY_CLEAR;
	if (buf->xtext->buffer == buf)
		gtk_xtext_accessible_schedule (buf->xtext);
}

static gboolean
gtk_xtext_check_ent_visibility (GtkXText * xtext, textentry *find_ent, int add)
{
	textentry *ent;
	FabulorXTextGeometry geometry;
	int lines;
	xtext_buffer *buf = xtext->buffer;
	int height;

	if (find_ent == NULL)
	{
		return FALSE;
	}

	if (!fabulor_xtext_geometry_from_widget (GTK_WIDGET (xtext), &geometry))
		return FALSE;
	height = geometry.height;

	ent = buf->pagetop_ent;
	/* If top line not completely displayed return FALSE */
	if (ent == find_ent && buf->pagetop_subline > 0)
	{
		return FALSE;
	}
	/* Loop through line positions looking for find_ent */
	lines = ((height + xtext->pixel_offset) / xtext->fontsize) + buf->pagetop_subline + add;
	while (ent)	
	{
		lines -= ent->subline_count;
		if (lines <= 0)
		{
			return FALSE;
		}
		if (ent == find_ent)
		{
			return TRUE;
		}
		ent = ent->next;
	}

	return FALSE;
}

void
gtk_xtext_check_marker_visibility (GtkXText * xtext)
{
	if (gtk_xtext_check_ent_visibility (xtext, xtext->buffer->marker_pos, 1))
		xtext->buffer->marker_seen = TRUE;
}

static void
gtk_xtext_unstrip_color (gint start, gint end, GSList *slp, GList **gl, gint maxo)
{
	gint off1, off2;
	GSList *cursl;
	offsets_t marks;
	offlen_t *meta;

	off1 = 0;
	cursl = slp;
	while (cursl)
	{
		meta = cursl->data;
		if (start < meta->len)
		{
			off1 = meta->off + start;
			break;
		}
		start -= meta->len;
		end -= meta->len;
		cursl = g_slist_next (cursl);
	}

	off2 = off1;
	while (cursl)
	{
		meta = cursl->data;
		if (end < meta->len)
		{
			off2 = meta->off + end;
			break;
		}
		end -= meta->len;
		cursl = g_slist_next (cursl);
	}
	if (!cursl)
	{
		off2 = maxo;
	}

	marks.o.start = off1;
	marks.o.end = off2;
	*gl = g_list_append (*gl, GUINT_TO_POINTER (marks.u));
}

/* Search a single textentry for occurrence(s) of search arg string */
static GList *
gtk_xtext_search_textentry (xtext_buffer *buf, textentry *ent)
{
	gchar *str;								/* text string to be searched */
	GList *gl = NULL;
	GSList *slp;
	gint lstr;
	int original_length = xtext_entry_original_length (ent);

	if (buf->search_text == NULL)
	{
		return gl;
	}

	str = gtk_xtext_strip_color (xtext_entry_original (ent), original_length, buf->xtext->scratch_buffer,
										  &lstr, &slp, !buf->xtext->ignore_hidden);

	/* Regular-expression matching --- */
	if (buf->search_flags & regexp)
	{
		GMatchInfo *gmi;
		gint start, end;

		if (buf->search_re == NULL)
		{
			return gl;
		}
		g_regex_match (buf->search_re, str, 0, &gmi);
		while (g_match_info_matches (gmi))
		{
			g_match_info_fetch_pos (gmi, 0,  &start, &end);
			gtk_xtext_unstrip_color (start, end, slp, &gl, original_length);
			g_match_info_next (gmi, NULL);
		}
		g_match_info_free (gmi);

	/* Non-regular-expression matching --- */
	} else {
		gchar *hay, *pos;
		gint lhay, off, len;
		gint match = buf->search_flags & case_match;

		hay = match? g_strdup (str): g_utf8_casefold (str, lstr);
		lhay = strlen (hay);

		for (pos = hay, len = lhay; len;
			  off += buf->search_lnee, pos = hay + off, len = lhay - off)
		{
			str = g_strstr_len (pos, len, buf->search_nee);
			if (str == NULL)
			{
				break;
			}
			off = str - hay;
			gtk_xtext_unstrip_color (off, off + buf->search_lnee,
											 slp, &gl, original_length);
		}

		g_free (hay);
	}

	/* Common processing --- */
	g_slist_free_full (slp, g_free);
	if (ent->nickname)
	{
		for (GList *match = gl; match; match = match->next)
		{
			offsets_t offsets;
			offsets.u = GPOINTER_TO_UINT (match->data);
			offsets.o.start = xtext_offset_to_display (ent, offsets.o.start, FALSE);
			offsets.o.end = xtext_offset_to_display (ent, offsets.o.end, TRUE);
			match->data = GUINT_TO_POINTER (offsets.u);
		}
	}
	return gl;
}

/* Add a list of found search results to an entry, maybe NULL */
static void
gtk_xtext_search_textentry_add (xtext_buffer *buf, textentry *ent, GList *gl, gboolean pre)
{
	ent->marks = gl;
	if (gl)
	{
		buf->search_found = (pre? g_list_prepend: g_list_append) (buf->search_found, ent);
		if (pre == FALSE && buf->hintsearch == NULL)
		{
			buf->hintsearch = ent;
		}
	}
}

/* Free all search information for a textentry */
static void
gtk_xtext_search_textentry_del (xtext_buffer *buf, textentry *ent)
{
	g_list_free (ent->marks);
	ent->marks = NULL;
	if (buf->cursearch && buf->cursearch->data == ent)
	{
		buf->cursearch = NULL;
		buf->curmark = NULL;
		buf->curdata.u = 0;
	}
	if (buf->pagetop_ent == ent)
	{
		buf->pagetop_ent = NULL;
	}
	if (buf->hintsearch == ent)
	{
		buf->hintsearch = NULL;
	}
	buf->search_found = g_list_remove (buf->search_found, ent);
}

/* Used only by glist_foreach */
static void
gtk_xtext_search_textentry_fini (gpointer entp, gpointer dummy)
{
	textentry *ent = entp;

	g_list_free (ent->marks);
	ent->marks = NULL;
}

/* Free all search information for all textentrys and the xtext_buffer */
static void
gtk_xtext_search_fini (xtext_buffer *buf)
{
	g_list_foreach (buf->search_found, gtk_xtext_search_textentry_fini, 0);
	g_list_free (buf->search_found);
	buf->search_found = NULL;
	g_free (buf->search_text);
	buf->search_text = NULL;
	g_free (buf->search_nee);
	buf->search_nee = NULL;
	buf->search_flags = 0;
	buf->cursearch = NULL;
	buf->curmark = NULL;
	/* but leave buf->curdata.u alone! */
	if (buf->search_re)
	{
		g_regex_unref (buf->search_re);
		buf->search_re = NULL;
	}
}

/* Returns TRUE if the base search information exists and is still okay to use */
static gboolean
gtk_xtext_search_init (xtext_buffer *buf, const gchar *text, gtk_xtext_search_flags flags, GError **perr)
{
	/* Of the five flags, backward and highlight_all do not need a new search */
	if (buf->search_found &&
		 strcmp (buf->search_text, text) == 0 &&
		 (buf->search_flags & case_match) == (flags & case_match) &&
		 (buf->search_flags & follow) == (flags & follow) &&
		 (buf->search_flags & regexp) == (flags & regexp))
	{
		return TRUE;
	}
	buf->hintsearch = buf->cursearch? buf->cursearch->data: NULL;
	gtk_xtext_search_fini (buf);
	buf->search_text = g_strdup (text);
	if (flags & regexp)
	{
		buf->search_re = g_regex_new (text, (flags & case_match)? 0: G_REGEX_CASELESS, 0, perr);
		if (perr && *perr)
		{
			return FALSE;
		}
	}
	else
	{
		if (flags & case_match)
		{
			buf->search_nee = g_strdup (text);
		}
		else
		{
			buf->search_nee = g_utf8_casefold (text, strlen (text));
		}
		buf->search_lnee = strlen (buf->search_nee);
	}
	buf->search_flags = flags;
	buf->cursearch = NULL;
	buf->curmark = NULL;
	/* but leave buf->curdata.u alone! */
	return FALSE;
}

#define BACKWARD (flags & backward)
#define FIRSTLAST(lp)  (BACKWARD? g_list_last(lp): g_list_first(lp))
#define NEXTPREVIOUS(lp) (BACKWARD? g_list_previous(lp): g_list_next(lp))
textentry *
gtk_xtext_search (GtkXText * xtext, const gchar *text, gtk_xtext_search_flags flags, GError **perr)
{
	textentry *ent = NULL;
	xtext_buffer *buf = xtext->buffer;
	GList *gl;

	if (buf->text_first == NULL)
	{
		return NULL;
	}

	/* If the text arg is NULL, one of these has been toggled: highlight follow */
	if (text == NULL)		/* Here on highlight or follow toggle */
	{
		gint oldfollow = buf->search_flags & follow;
		gint newfollow = flags & follow;

		/* If "Follow" has just been checked, search possible new textentries --- */
		if (newfollow && (newfollow != oldfollow))
		{
			gl = g_list_last (buf->search_found);
			ent = gl? gl->data: buf->text_first;
			for (; ent; ent = ent->next)
			{
				GList *gl;

				gl = gtk_xtext_search_textentry (buf, ent);
				gtk_xtext_search_textentry_add (buf, ent, gl, FALSE);
			}
		}
		buf->search_flags = flags;
		ent = buf->pagetop_ent;
	}

	/* if the text arg is "", the reset button has been clicked or Control-Shift-F has been hit */
	else if (text[0] == 0)		/* Let a null string do a reset. */
	{
		gtk_xtext_search_fini (buf);
	}

	/* If the text arg is neither NULL nor "", it's the search string */
	else
	{
		if (gtk_xtext_search_init (buf, text, flags, perr) == FALSE)	/* If a new search: */
		{
			if (perr && *perr)
			{
				return NULL;
			}
			for (ent = buf->text_first; ent; ent = ent->next)
			{
				GList *gl;

				gl = gtk_xtext_search_textentry (buf, ent);
				gtk_xtext_search_textentry_add (buf, ent, gl, TRUE);
			}
			buf->search_found = g_list_reverse (buf->search_found);
		}

		/* Now base search results are in place. */

		if (buf->search_found)
		{
			/* If we're in the midst of moving among found items */
			if (buf->cursearch)
			{
				ent = buf->cursearch->data;
				buf->curmark = NEXTPREVIOUS (buf->curmark);
				if (buf->curmark == NULL)
				{
					/* We've returned all the matches for this textentry. */
					buf->cursearch = NEXTPREVIOUS (buf->cursearch);
					if (buf->cursearch)
					{
						ent = buf->cursearch->data;
						buf->curmark = FIRSTLAST (ent->marks);
					}
					else	/* We've returned all the matches for all textentries */
					{
						ent = NULL;
					}
				}
			}

			/* If user changed the search, let's look starting where he was */
			else if (buf->hintsearch)
			{
				GList *mark;
				offsets_t last, this;
				/*
				 * If we already have a 'current' item from the last search, and if
				 * the first character of an occurrence on this line for this new search
				 * is within that former item, use the occurrence as current.
				 */
				ent = buf->hintsearch;
				last.u = buf->curdata.u;
				for (mark = ent->marks; mark; mark = mark->next)
				{
					this.u = GPOINTER_TO_UINT (mark->data);
					if (this.o.start >= last.o.start && this.o.start < last.o.end)
					break;
				}
				if (mark == NULL)
				{
					for (ent = buf->hintsearch; ent; ent = BACKWARD? ent->prev: ent->next)
						if (ent->marks)
							break;
					mark = ent? FIRSTLAST (ent->marks): NULL;
				}
				buf->cursearch = g_list_find (buf->search_found, ent);
				buf->curmark = mark;
			}

			/* This is a fresh search */
			else
			{
				buf->cursearch = FIRSTLAST (buf->search_found);
				ent = buf->cursearch->data;
				buf->curmark = FIRSTLAST (ent->marks);
			}
			buf->curdata.u = (buf->curmark)? GPOINTER_TO_UINT (buf->curmark->data): 0;
		}
	}
	buf->hintsearch = ent;

	if (!gtk_xtext_check_ent_visibility (xtext, ent, 1))
	{
		GtkAdjustment *adj = xtext->adj;
		float value;

		buf->pagetop_ent = NULL;
		for (value = 0, ent = buf->text_first;
			  ent && ent != buf->hintsearch; ent = ent->next)
		{
			value += ent->subline_count;
		}
		if (value > xtext_adj_get_upper (adj) - xtext_adj_get_page_size (adj))
		{
			value = xtext_adj_get_upper (adj) - xtext_adj_get_page_size (adj);
		}
		else if ((flags & backward)  && ent)
		{
			value -= xtext_adj_get_page_size (adj) -
				ent->subline_count;
			if (value < 0)
			{
				value = 0;
			}
		}
		xtext_adj_set_value (adj, value);
	}

	gtk_widget_queue_draw (GTK_WIDGET (xtext));

	return buf->hintsearch;
}
#undef BACKWARD
#undef FIRSTLAST
#undef NEXTPREVIOUS

static int
gtk_xtext_render_page_timeout (GtkXText * xtext)
{
	GtkAdjustment *adj = xtext->adj;

	xtext->add_io_tag = 0;

	/* less than a complete page? */
	if (xtext->buffer->num_lines <= xtext_adj_get_page_size (adj))
	{
		xtext->force_render = FALSE;
		xtext->buffer->old_value = 0;
		xtext_adj_set_value (adj, 0);
		gtk_xtext_render_page (xtext);
	} else if (xtext->buffer->scrollbar_down)
	{
		xtext->force_render = FALSE;
		g_signal_handler_block (xtext->adj, xtext->vc_signal_tag);
		gtk_xtext_adjustment_set (xtext->buffer, FALSE);
		xtext_adj_set_value (adj,
			xtext_adj_get_upper (adj) - xtext_adj_get_page_size (adj));
		g_signal_handler_unblock (xtext->adj, xtext->vc_signal_tag);
		xtext->buffer->old_value = xtext_adj_get_value (adj);
		gtk_xtext_render_page (xtext);
	} else
	{
		gtk_xtext_adjustment_set (xtext->buffer, TRUE);
		if (xtext->force_render)
		{
			xtext->force_render = FALSE;
			gtk_xtext_render_page (xtext);
		}
	}

	return 0;
}

/* append a textentry to our linked list */

static void
gtk_xtext_append_entry (xtext_buffer *buf, textentry * ent, time_t stamp)
{
	int i;
	gboolean trimmed_visible = FALSE;
	FabulorXTextAppendRefresh refresh_plan;

	/* we don't like tabs */
	i = 0;
	while (i < ent->str_len)
	{
		if (ent->str[i] == '\t')
			ent->str[i] = ' ';
		i++;
	}

	ent->stamp = stamp;
	if (stamp == 0)
		ent->stamp = time (0);
	ent->slp = NULL;
	ent->str_width = gtk_xtext_text_width_ent (buf->xtext, ent);
	ent->mark_start = -1;
	ent->mark_end = -1;
	ent->next = NULL;
	ent->marks = NULL;
	ent->subline_count = 0;

	if (ent->indent < MARGIN)
		ent->indent = MARGIN;	  /* 2 pixels is the left margin */

	/* append to our linked list */
	if (buf->text_last)
		buf->text_last->next = ent;
	else
		buf->text_first = ent;
	ent->prev = buf->text_last;
	buf->text_last = ent;

	ent->sublines = NULL;
	buf->num_lines += gtk_xtext_lines_taken (buf, ent);

	if ((buf->marker_pos == NULL || buf->marker_seen) &&
		(buf->xtext->buffer != buf ||
		 !fabulor_gtk_widget_has_toplevel_focus (GTK_WIDGET (buf->xtext))))
	{
		buf->marker_pos = ent;
		buf->marker_state = MARKER_IS_SET;
		dontscroll (buf); /* force scrolling off */
		buf->marker_seen = FALSE;
	}

	while (fabulor_xtext_should_trim_oldest (buf->xtext->max_lines,
		buf->num_lines, buf->text_first != buf->text_last))
	{
		trimmed_visible |= gtk_xtext_remove_top_internal (buf, FALSE);
	}

	refresh_plan = fabulor_xtext_append_refresh_plan (
		buf->xtext->buffer == buf, buf->xtext->add_io_tag != 0,
		buf->scrollbar_down);
	if (buf->xtext->buffer == buf &&
		(buf->num_lines - 1) <= xtext_adj_get_page_size (buf->xtext->adj))
		dontscroll (buf);
	if (refresh_plan != FABULOR_XTEXT_APPEND_REFRESH_NONE)
	{
		if (buf->xtext->add_io_tag)
		{
			g_source_remove (buf->xtext->add_io_tag);
			buf->xtext->add_io_tag = 0;
		}
		/* remove scrolling events */
		if (buf->xtext->io_tag)
		{
			g_source_remove (buf->xtext->io_tag);
			buf->xtext->io_tag = 0;
		}
		if (trimmed_visible)
			buf->xtext->force_render = TRUE;
		if (refresh_plan == FABULOR_XTEXT_APPEND_REFRESH_IMMEDIATE)
			gtk_xtext_render_page_timeout (buf->xtext);
		else
			buf->xtext->add_io_tag = g_idle_add ((GSourceFunc)
									gtk_xtext_render_page_timeout,
									buf->xtext);
	} else if (trimmed_visible && buf->xtext->buffer == buf)
	{
		/* A pending refresh must repaint if trimming changed visible rows. */
		buf->xtext->force_render = TRUE;
	}
	if (buf->scrollbar_down)
	{
		buf->old_value = buf->num_lines -
			xtext_adj_get_page_size (buf->xtext->adj);
		if (buf->old_value < 0)
			buf->old_value = 0;
	}
	if (buf->search_flags & follow)
	{
		GList *gl;

		gl = gtk_xtext_search_textentry (buf, ent);
		gtk_xtext_search_textentry_add (buf, ent, gl, FALSE);
	}
	if (buf->xtext->buffer == buf)
		gtk_xtext_accessible_schedule (buf->xtext);
}

/* the main two public functions */

static void
xtext_append_indented (xtext_buffer *buf,
								 unsigned char *left_text, int left_len,
								 unsigned char *right_text, int right_len,
								 time_t stamp, int nick_start, int nick_length, int limit)
{
	textentry *ent;
	unsigned char *str;
	int space;
	int tempindent;
	int prefix_width;
	int min_indent;

	if (left_len == -1)
		left_len = strlen (left_text);

	if (right_len == -1)
		right_len = strlen (right_text);

	if (left_len + right_len + 2 >= sizeof (buf->xtext->scratch_buffer))
		right_len = sizeof (buf->xtext->scratch_buffer) - left_len - 2;

	if (right_len > 0 && right_text[right_len-1] == '\n')
		right_len--;

	ent = g_malloc (left_len + right_len + 2 + sizeof (textentry) +
		(nick_length ? XTEXT_NAME_ELLIPSIS_LEN : 0));
	str = (unsigned char *) ent + sizeof (textentry);

	if (left_len)
		memcpy (str, left_text, left_len);
	str[left_len] = ' ';
	if (right_len)
		memcpy (str + left_len + 1, right_text, right_len);
	str[left_len + 1 + right_len] = 0;

	ent->left_len = left_len;
	ent->str = str;
	ent->str_len = left_len + 1 + right_len;
	xtext_project_nickname (ent, nick_start, nick_length, limit,
		sizeof (buf->xtext->scratch_buffer));
	prefix_width = gtk_xtext_text_width (buf->xtext, str, ent->left_len + 1);
	ent->indent = buf->indent - prefix_width;

	/* This is copied into the scratch buffer later, double check math */
	g_assert (ent->str_len < sizeof (buf->xtext->scratch_buffer));

	if (buf->time_stamp)
		space = buf->xtext->stamp_width;
	else
		space = 0;

	min_indent = MARGIN + space;

	/* do we need to auto adjust the separator position? */
	if (buf->xtext->auto_indent &&
		 buf->indent < buf->xtext->max_auto_indent &&
		 ent->indent < min_indent)
	{
		tempindent = min_indent + prefix_width;

		/* Ignore tiny one-pixel style nudges.
		 * They can trigger expensive full-width recalculations and are
		 * perceived as a slight delay when sending messages with indenting on. */
		if (tempindent > buf->indent + buf->xtext->space_width)
			buf->indent = tempindent;

		buf->indent = fabulor_xtext_auto_indent (buf->indent,
			min_indent + 2 * buf->xtext->space_width,
			buf->xtext->max_auto_indent, buf->xtext->space_width);

		if (buf->indent > ent->indent + prefix_width)
		{
			dontscroll (buf);
			gtk_xtext_recalc_widths (buf, FALSE);

			ent->indent = buf->indent - prefix_width;
			buf->xtext->force_render = TRUE;
		}
	}

	gtk_xtext_append_entry (buf, ent, stamp);
}

static void
xtext_append_plain (xtext_buffer *buf, unsigned char *text, int len, time_t stamp,
					int nick_start, int nick_length, int limit)
{
	textentry *ent;
	gboolean truncate = FALSE;

	if (len == -1)
		len = strlen (text);

	if (len > 0 && text[len-1] == '\n')
		len--;

	if (len >= sizeof (buf->xtext->scratch_buffer))
	{
		len = sizeof (buf->xtext->scratch_buffer) - 1;
		truncate = TRUE;
	}

	ent = g_malloc (len + 1 + sizeof (textentry) +
		(nick_length ? XTEXT_NAME_ELLIPSIS_LEN : 0));
	ent->str = (unsigned char *) ent + sizeof (textentry);
	ent->str_len = len;
	ent->str[0] = '\0';
	if (len)
	{
		if (!truncate)
		{
			memcpy (ent->str, text, len);
			ent->str[len] = '\0';
		}
		else
		{
			safe_strcpy (ent->str, text, sizeof (buf->xtext->scratch_buffer));
			ent->str_len = strlen (ent->str);
		}
	}
	ent->indent = 0;
	ent->left_len = -1;
	xtext_project_nickname (ent, nick_start, nick_length, limit,
		sizeof (buf->xtext->scratch_buffer));

	gtk_xtext_append_entry (buf, ent, stamp);
}

void
gtk_xtext_append (xtext_buffer *buf, unsigned char *text, int len, time_t stamp)
{
	xtext_append_plain (buf, text, len, stamp, 0, 0, 0);
}

void
gtk_xtext_append_indent (xtext_buffer *buf,
						unsigned char *left_text, int left_len,
						unsigned char *right_text, int right_len, time_t stamp)
{
	xtext_append_indented (buf, left_text, left_len, right_text, right_len, stamp, 0, 0, 0);
}

void
gtk_xtext_append_nick (xtext_buffer *buf, unsigned char *text, int len,
					  int body_offset, time_t stamp, int nick_start, int nick_length, int limit)
{
	if (body_offset < 0)
		xtext_append_plain (buf, text, len, stamp, nick_start, nick_length, limit);
	else
		xtext_append_indented (buf, text, MAX (0, body_offset - 1),
			text + body_offset, len - body_offset, stamp,
			nick_start + (body_offset == 0), nick_length, limit);
}

gboolean
gtk_xtext_is_empty (xtext_buffer *buf)
{
	return buf->text_first == NULL;
}


int
gtk_xtext_lastlog (xtext_buffer *out, xtext_buffer *search_area)
{
	textentry *ent;
	int matches;
	GList *gl;

	ent = search_area->text_first;
	matches = 0;

	while (ent)
	{
		gl = gtk_xtext_search_textentry (out, ent);
		if (gl)
		{
			matches++;
			/* copy the text over */
			if (ent->nickname)
			{
				XTextNickname *nick = ent->nickname;
				int left_len = ent->left_len < 0 ? -1 :
					xtext_offset_to_original (ent, ent->left_len);
				if (left_len >= 0)
					xtext_append_indented (out, nick->original, left_len,
						nick->original + left_len + 1, nick->original_length - left_len - 1,
						0, nick->nick_start, nick->original_end - nick->nick_start, nick->limit);
				else
					xtext_append_plain (out, nick->original, nick->original_length, 0,
						nick->nick_start, nick->original_end - nick->nick_start, nick->limit);
			}
			else if (search_area->xtext->auto_indent && ent->left_len >= 0)
			{
				gtk_xtext_append_indent (out, ent->str, ent->left_len,
												 ent->str + ent->left_len + 1,
												 ent->str_len - ent->left_len - 1, 0);
			}
			else
			{
				gtk_xtext_append (out, ent->str, ent->str_len, 0);
			}

			if (out->text_last)
			{
				out->text_last->stamp = ent->stamp;
				gtk_xtext_search_textentry_add (out, out->text_last, gl, TRUE);
			}
		}
		ent = ent->next;
	}
	out->search_found = g_list_reverse (out->search_found);

	return matches;
}

void
gtk_xtext_foreach (xtext_buffer *buf, GtkXTextForeach func, void *data)
{
	textentry *ent = buf->text_first;

	while (ent)
	{
		(*func) (buf->xtext, xtext_entry_original (ent), data);
		ent = ent->next;
	}
}

void
gtk_xtext_set_indent (GtkXText *xtext, gboolean indent)
{
	xtext->auto_indent = indent;
}

void
gtk_xtext_set_max_indent (GtkXText *xtext, int max_auto_indent)
{
	xtext->max_auto_indent = max_auto_indent;
}

void
gtk_xtext_scroll_to_bottom (GtkXText *xtext)
{
	g_return_if_fail (GTK_IS_XTEXT (xtext));
	if (!xtext->buffer || !xtext->adj)
		return;

	xtext->buffer->scrollbar_down = TRUE;
	fabulor_gtk_adjustment_scroll_to_end (xtext->adj);
	gtk_widget_queue_draw (GTK_WIDGET (xtext));
}

gboolean
gtk_xtext_is_at_bottom (GtkXText *xtext)
{
	g_return_val_if_fail (GTK_IS_XTEXT (xtext), TRUE);
	return !xtext->buffer || xtext->buffer->scrollbar_down;
}

void
gtk_xtext_set_max_lines (GtkXText *xtext, int max_lines)
{
	xtext->max_lines = max_lines;
}

void
gtk_xtext_set_show_marker (GtkXText *xtext, gboolean show_marker)
{
	xtext->marker = show_marker;
}

void
gtk_xtext_set_show_separator (GtkXText *xtext, gboolean show_separator)
{
	xtext->separator = show_separator;
}

void
gtk_xtext_set_thin_separator (GtkXText *xtext, gboolean thin_separator)
{
	xtext->thinline = thin_separator;
}

void
gtk_xtext_set_time_stamp (xtext_buffer *buf, gboolean time_stamp)
{
	buf->time_stamp = time_stamp;
	if (buf->xtext->buffer == buf)
		gtk_xtext_accessible_schedule (buf->xtext);
}

void
gtk_xtext_set_urlcheck_function (GtkXText *xtext, int (*urlcheck_function) (GtkWidget *, char *))
{
	xtext->urlcheck_function = urlcheck_function;
}

void
gtk_xtext_set_wordwrap (GtkXText *xtext, gboolean wordwrap)
{
	xtext->wordwrap = wordwrap;
}

void
gtk_xtext_set_marker_last (session *sess)
{
	xtext_buffer *buf = sess->res->buffer;

	buf->marker_pos = buf->text_last;
	buf->marker_state = MARKER_IS_SET;
}

void
gtk_xtext_reset_marker_pos (GtkXText *xtext)
{
	if (xtext->buffer->marker_pos)
	{
		xtext->buffer->marker_pos = NULL;
		dontscroll (xtext->buffer); /* force scrolling off */
		gtk_xtext_render_page (xtext);
		xtext->buffer->marker_state = MARKER_RESET_MANUALLY;
	}
}

int
gtk_xtext_moveto_marker_pos (GtkXText *xtext)
{
	gdouble value = 0;
	xtext_buffer *buf = xtext->buffer;
	textentry *ent = buf->text_first;
	GtkAdjustment *adj = xtext->adj;

	if (buf->marker_pos == NULL)
		return buf->marker_state;

	if (gtk_xtext_check_ent_visibility (xtext, buf->marker_pos, 1) == FALSE)
	{
		while (ent)
		{
			if (ent == buf->marker_pos)
				break;
			value += ent->subline_count;
			ent = ent->next;
		}
		if (value >= xtext_adj_get_value (adj) &&
			value < xtext_adj_get_value (adj) + xtext_adj_get_page_size (adj))
			return MARKER_IS_SET;
		value -= xtext_adj_get_page_size (adj) / 2;
		if (value < 0)
			value = 0;
		if (value > xtext_adj_get_upper (adj) - xtext_adj_get_page_size (adj))
			value = xtext_adj_get_upper (adj) - xtext_adj_get_page_size (adj);
		xtext_adj_set_value (adj, value);
		gtk_xtext_render_page (xtext);
	}

	/* If we previously lost marker position to scrollback limit -- */
	if (buf->marker_pos == buf->text_first &&
		 buf->marker_state == MARKER_RESET_BY_KILL)
		return MARKER_RESET_BY_KILL;
	else
		return MARKER_IS_SET;
}

void
gtk_xtext_buffer_show (GtkXText *xtext, xtext_buffer *buf, int render)
{
	FabulorXTextGeometry geometry;
	int w, h;
	int previous_width;
	gint64 started = 0;
	gint64 widths_us = 0;
	gint64 wraps_us = 0;

	buf->xtext = xtext;

	if (xtext->buffer == buf)
		return;

/*printf("text_buffer_show: xtext=%p buffer=%p\n", xtext, buf);*/

	if (xtext->add_io_tag)
	{
		g_source_remove (xtext->add_io_tag);
		xtext->add_io_tag = 0;
	}

	if (xtext->io_tag)
	{
		g_source_remove (xtext->io_tag);
		xtext->io_tag = 0;
	}

	if (!gtk_widget_get_realized (GTK_WIDGET (xtext)))
		gtk_widget_realize (GTK_WIDGET (xtext));

	if (!fabulor_xtext_geometry_from_widget (GTK_WIDGET (xtext), &geometry))
	{
		/*
		 * The first channel-tree selection can precede the widget's initial
		 * allocation. Attach its buffer now so startup output is not written
		 * behind the empty construction buffer; allocation will calculate the
		 * final wrapping and adjustment once the widget has a usable size.
		 */
		xtext->buffer = buf;
		xtext->force_render = TRUE;
		gtk_xtext_accessible_schedule (xtext);
		gtk_widget_queue_draw (GTK_WIDGET (xtext));
		return;
	}
	h = geometry.height;
	w = geometry.width;
	previous_width = buf->window_width;
	if (fabulor_ui_profile_enabled ())
		started = g_get_monotonic_time ();

	/* after a font change */
	if (buf->needs_recalc)
	{
		gint64 phase_started = started ? g_get_monotonic_time () : 0;

		buf->needs_recalc = FALSE;
		gtk_xtext_recalc_widths (buf, TRUE);
		if (phase_started)
			widths_us = g_get_monotonic_time () - phase_started;
	}

	/* now change to the new buffer */
	xtext->buffer = buf;
	gtk_xtext_accessible_schedule (xtext);
	gtk_widget_trigger_tooltip_query (GTK_WIDGET (xtext));
	dontscroll (buf);	/* force scrolling off */
	{
		gdouble lower = 0;
		gdouble value = buf->old_value;
		gdouble upper = buf->num_lines;
		gdouble page_size = xtext_adj_get_page_size (xtext->adj);

		/* if the scrollbar was down, keep it down */
		if (xtext->buffer->scrollbar_down && value < upper - page_size)
			value = upper - page_size;

		if (upper == 0)
			upper = 1;
		/* sanity check */
		else if (value > upper - page_size)
		{
			/*buf->pagetop_ent = NULL;*/
			value = upper - page_size;
			if (value < 0)
				value = 0;
		}

		xtext_adjustment_apply (xtext->adj, lower, upper, value, page_size);
	}

	if (render)
	{
		/* did the window change size since this buffer was last shown? */
		if (buf->window_width != w)
		{
			gint64 phase_started = started ? g_get_monotonic_time () : 0;

			buf->window_width = w;
			buf->window_height = h;
			gtk_xtext_calc_lines (buf, FALSE);
			if (phase_started)
				wraps_us = g_get_monotonic_time () - phase_started;
			if (buf->scrollbar_down)
				xtext_adj_set_value (xtext->adj,
					xtext_adj_get_upper (xtext->adj) -
					xtext_adj_get_page_size (xtext->adj));
		} else if (buf->window_height != h)
		{
			buf->window_height = h;
			buf->pagetop_ent = NULL;
			if (buf->scrollbar_down)
				xtext_adj_set_value (xtext->adj,
					xtext_adj_get_upper (xtext->adj));
			gtk_xtext_adjustment_set (buf, FALSE);
		}

		if (started)
			fabulor_ui_profile_log ("transcript",
				"total_us=%" G_GINT64_FORMAT
				" widths_us=%" G_GINT64_FORMAT
				" wraps_us=%" G_GINT64_FORMAT
				" width=%d->%d height=%d render=%d lines=%d",
				g_get_monotonic_time () - started, widths_us, wraps_us,
				previous_width, w, h, render, buf->num_lines);

		gtk_xtext_render_page (xtext);
		{
			GtkAllocation allocation;
			gdouble lower = 0;
			gdouble upper = buf->num_lines;
			gdouble value = gtk_adjustment_get_value (xtext->adj);
			gdouble page_size;

			if (upper == 0)
				upper = 1;

			gtk_widget_get_allocation (GTK_WIDGET (xtext), &allocation);
			page_size = allocation.height / xtext->fontsize;

			if (value > upper - page_size)
			{
				buf->scrollbar_down = TRUE;
				value = upper - page_size;
			}

			if (value < 0)
				value = 0;

			xtext_adjustment_apply (xtext->adj, lower, upper, value, page_size);
			gtk_adjustment_set_page_increment (xtext->adj, page_size);
			g_signal_emit_by_name (xtext->adj, "value-changed");
		}
	}
}

xtext_buffer *
gtk_xtext_buffer_new (GtkXText *xtext)
{
	xtext_buffer *buf;

	buf = g_new0 (xtext_buffer, 1);
	buf->old_value = -1;
	buf->xtext = xtext;
	buf->scrollbar_down = TRUE;
	buf->indent = xtext->space_width * 2;
	dontscroll (buf);

	return buf;
}

void
gtk_xtext_buffer_free (xtext_buffer *buf)
{
	textentry *ent, *next;

	if (buf->xtext->buffer == buf)
	{
		buf->xtext->buffer = buf->xtext->orig_buffer;
		gtk_xtext_accessible_schedule (buf->xtext);
	}

	if (buf->xtext->selection_buffer == buf)
		buf->xtext->selection_buffer = NULL;

	if (buf->search_found)
	{
		gtk_xtext_search_fini (buf);
	}

	ent = buf->text_first;
	while (ent)
	{
		next = ent->next;
		g_free (ent->nickname);
		g_free (ent);
		ent = next;
	}

	g_free (buf);
}
