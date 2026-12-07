 /*
  * UAE - The Un*x Amiga Emulator
  *
  * Keyboard buffer. Not really needed for X, but for SVGAlib and possibly
  * Mac and DOS ports.
  *
  * (c) 1996 Bernd Schmidt
  */

#ifndef UAE_KEYBUF_H
#define UAE_KEYBUF_H

extern int get_next_key(void);
extern int keys_available(void);
extern int record_key(int, bool);
extern int record_key_direct(int, bool);
extern void keybuf_init(void);
extern int getcapslockstate(void);
extern void setcapslockstate(int);
// Types ISO-8859-1 text on the guest's keyboard layout.
extern void keybuf_inject(const uae_char*);
// The guest's keyboard layout, as the boot ROM reports it (see
// keymap_typing.h); keybuf_inject() uses the US layout until then. Cleared
// on reset.
extern void keybuf_set_guest_keymap(const uae_u8 *data, size_t size);
extern void keybuf_clear_guest_keymap(void);
extern void keybuf_ignore_next_release(void);
extern void keybuf_vsync(void);
#endif /* UAE_KEYBUF_H */
