#pragma once

bool initvideograb(const TCHAR *filename);
void uninitvideograb(void);
// Call before SDL_Quit(). Returns false when a camera probe is still inside SDL,
// in which case SDL must not be shut down.
bool shutdownvideograb(void);
bool getvideograb(long **buffer, int *width, int *height);
void pausevideograb(int pause);
uae_s64 getsetpositionvideograb(uae_s64 framepos);
uae_s64 getdurationvideograb(void);
bool isvideograb(void);
bool getpausevideograb(void);
void setvolumevideograb(int volume);
void setmastervolumevideograb(int volume, bool mute);
void setsoundoutputvideograb(bool enabled);
void setchflagsvideograb(int chflags, bool mute);
void isvideograb_status(void);
