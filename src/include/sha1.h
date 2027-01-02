#pragma once

// Incremental form of get_sha1 for large media. Each reader owns its state
// and result buffer; get_sha1_txt returns a shared buffer.
struct sha1_context
{
	unsigned long total[2];
	unsigned long state[5];
	unsigned char buffer[64];
};

void sha1_starts(sha1_context* ctx);
void sha1_update(sha1_context* ctx, unsigned char* input, int length);
void sha1_finish(sha1_context* ctx, unsigned char output[20]);
