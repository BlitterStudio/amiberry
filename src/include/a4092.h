#ifndef UAE_A4092_H
#define UAE_A4092_H

#include "uae/types.h"

struct a4092_state;
struct ncr_state;
struct romconfig;

extern const uae_u8 a4092_autoconfig[16];
struct a4092_state *a4092_new(struct ncr_state *ncr, struct romconfig *rc);
void a4092_free(struct a4092_state *board);
void a4092_reset(struct a4092_state *board);
int a4092_assigned_vector(const struct a4092_state *board);
uae_u32 a4092_access(struct a4092_state *board, uaecptr addr, int size, bool write, uae_u32 value);

#endif /* UAE_A4092_H */
