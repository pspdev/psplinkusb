#include <assert.h>
#include "../psplink/unwind.h"

int main(void)
{
	unsigned code[] = {0x27bdfff0, 0xafbf000c, 0};
	unsigned stack[] = {0, 0, 0, 0x08801234};
	unsigned used, ra;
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
