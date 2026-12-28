#include <assert.h>
#include "../psplink/unwind.h"

int main(void)
{
	/* The same stack is valid on the observed 55 MiB partition only. */
	const unsigned start = 0x08800000, small = 24u << 20, large = 55u << 20;
	assert(user_range(start, large, 0x0bebe000, 8192));
	assert(user_range(start, large, 0x0bebfeb8, 4));
	assert(!user_range(start, small, 0x0bebe000, 8192));
	assert(user_range(start, small, 0x09fffffc, 4));
	assert(!user_range(start, small, 0x09fffffc, 8));
	assert(user_range(start, large, 0x0beffffc, 4));
	assert(!user_range(start, large, 0x0bf00000, 4));
	assert(!user_range(start, large, 0x0bebfeb9, 4));
	assert(!user_range(start, large, start - 4, 4));
	assert(!user_range(start, large, start, ~0u));
	assert(!user_range(start, ~0u, start, 4));
	assert(!user_range(start, 0, start, 4));
	assert(!user_range(0x88000000, 4096, 0x88000000, 4));
	/* The checkpoint follows a delay call. Its saved RA points eight
	 * bytes beyond the worker's call instruction. */
	unsigned probe[] = {0x3c040001, 0x27bdfff8, 0xafbf0004, 0x0c000051, 0x348486a0};
	unsigned saved[] = {0, 0x08804044};
	unsigned used, ra;
	assert(caller_frame(probe, 5, saved, 2, &used, &ra));
	assert(used == 2 && ra - 8 == 0x0880403c);

	unsigned code[] = {0x27bdfff0, 0xafbf000c, 0};
	unsigned stack[] = {0, 0, 0, 0x08801234};
	assert(caller_frame(code, 3, stack, 4, &used, &ra));
	assert(used == 4 && ra == stack[3]);
	assert(!caller_frame(code, 3, stack, 3, &used, &ra));
	assert(!caller_frame(code, 1, stack, 4, &used, &ra));
	code[2] = 0x03e00008;
	assert(!caller_frame(code, 3, stack, 4, &used, &ra));
	code[1] = 0xafbf0010;
	assert(!caller_frame(code, 2, stack, 4, &used, &ra));
	code[1] = 0xafbf0003;
	assert(!caller_frame(code, 2, stack, 4, &used, &ra));
	return 0;
}
