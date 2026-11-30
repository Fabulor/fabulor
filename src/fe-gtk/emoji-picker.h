#ifndef FABULOR_EMOJI_PICKER_H
#define FABULOR_EMOJI_PICKER_H

#include <gtk/gtk.h>

/* Both icon activation and GtkText's existing emoji action use this chooser. */
void fabulor_emoji_picker_set_font_file (const char *filename);
gboolean fabulor_emoji_picker_native_popup (GtkEntry *entry);
void fabulor_emoji_picker_bind_entry (GtkEntry *entry);

#endif
