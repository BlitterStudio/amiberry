#ifndef UAE_SCP_H
#define UAE_SCP_H

#include "uae/types.h"

int scp_open(struct zfile *zf, int drv, int *num_tracks);
void scp_close(int drv);
// The MFM and timing buffers each contain buffer_words entries.
bool scp_loadtrack(
    uae_u16 *mfmbuf, uae_u16 *tracktiming, unsigned int buffer_words,
    int drv, int track, int *tracklength);
bool scp_loadrevolution(
    uae_u16 *mfmbuf, uae_u16 *tracktiming, unsigned int buffer_words,
    int drv, int *tracklength);

#endif /* UAE_SCP_H */
