#ifndef PSPLINK_UNWIND_H
#define PSPLINK_UNWIND_H

/* Partition 2 varies with the model and memory configuration. Reject
 * malformed bounds before computing an end address or dereferencing RAM. */
static inline int user_range(unsigned start, unsigned bytes, unsigned base, unsigned size)
{
	return start >= 0x08800000 && start < 0x0c000000 &&
		bytes <= 0x0c000000 - start && !(base & 3) && size &&
		base >= start && size <= bytes && base - start <= bytes - size;
}

/* Best effort for fixed-size MIPS ABI frames. Inspect only instructions
 * preceding the fault/call, never beyond the module text or a prior return.
 * Stop on unsupported prologues rather than scanning arbitrary stack words. */
static inline int caller_frame(const unsigned *text, unsigned words,
                               const unsigned *stack, unsigned available,
                               unsigned *used, unsigned *ra)
{
	unsigned slot = ~0u;
	for(unsigned i = 0; i < words && i < 256; i++)
	{
		unsigned op = text[words - 1 - i];
		if(op == 0x03e00008 || (op >> 16) == 0x8fbf) /* jr ra / lw ra */
			break;
		if((op >> 16) == 0xafbf) /* sw ra, offset(sp) */
		{
			if(slot != ~0u || (op & 0x8003))
				return 0;
			slot = (op & 0xffff) / 4;
		}
		if((op >> 16) == 0x27bd) /* addiu sp, sp, -size */
		{
			if(!(op & 0x8000) || (op & 3))
				return 0;
			unsigned size = (0x10000 - (op & 0xffff)) / 4;
			if(size > available || slot >= size)
				return 0;
			*used = size;
			*ra = stack[slot];
			return 1;
		}
	}
	return 0;
}

#endif
