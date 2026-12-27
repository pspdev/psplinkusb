/* Recognize the controller wrappers before patching their call sites. */
#ifndef REMOTEJOY_CTRL_WRAPPER_H
#define REMOTEJOY_CTRL_WRAPPER_H

#include <stdint.h>

/* MIPS J-format instruction fields used by the controller hooks. */
#define MIPS_OPCODE_MASK       0xFC000000U
#define MIPS_OPCODE_J          0x08000000U
#define MIPS_OPCODE_JAL        0x0C000000U
#define MIPS_JUMP_INDEX_MASK   0x03FFFFFFU

/* Exact instructions in the four-argument firmware 6.61 wrappers. */
#define CTRL_WRAPPER_ALLOC_STACK  0x27BDFFF0U /* addiu sp, sp, -16 */
#define CTRL_WRAPPER_ZERO_PORT    0x00003021U /* move a2, zero */
#define CTRL_WRAPPER_SAVE_RA      0xAFBF0000U /* sw ra, 0(sp) */
#define CTRL_WRAPPER_ZERO_MODE    0x00003821U /* move a3, zero */
#define CTRL_WRAPPER_LOAD_MODE    0x24070000U /* addiu a3, zero, mode */
#define CTRL_WRAPPER_RESTORE_RA   0x8FBF0000U /* lw ra, 0(sp) */
#define CTRL_WRAPPER_RETURN       0x03E00008U /* jr ra */
#define CTRL_WRAPPER_FREE_STACK   0x27BD0010U /* addiu sp, sp, 16 */

/* Layout values are the index of the JAL instruction in each wrapper. */
enum CtrlWrapperLayout
{
	CTRL_WRAPPER_UNKNOWN = 0,
	CTRL_WRAPPER_LEGACY = 2,
	CTRL_WRAPPER_FOUR_ARGS = 3
};

/* Internal sceCtrl mode flags, independent of public PSP_CTRL button masks. */
enum CtrlWrapperMode
{
	CTRL_WRAPPER_PEEK = 0,
	CTRL_WRAPPER_NEGATIVE = 1,
	CTRL_WRAPPER_READ = 2
};

static inline enum CtrlWrapperLayout ctrl_wrapper_layout(const uint32_t *code, unsigned int mode)
{
	/* Firmware 6.61 passes the port in a2 and the read/negative flags in a3.
	 * Verify the complete wrapper, including the mode in the delay slot. */
	uint32_t mode_inst = mode ? (CTRL_WRAPPER_LOAD_MODE | mode) : CTRL_WRAPPER_ZERO_MODE;
	if(code[0] == CTRL_WRAPPER_ALLOC_STACK &&
		code[1] == CTRL_WRAPPER_ZERO_PORT &&
		code[2] == CTRL_WRAPPER_SAVE_RA &&
		(code[CTRL_WRAPPER_FOUR_ARGS] & MIPS_OPCODE_MASK) == MIPS_OPCODE_JAL &&
		code[4] == mode_inst &&
		code[5] == CTRL_WRAPPER_RESTORE_RA &&
		code[6] == CTRL_WRAPPER_RETURN &&
		code[7] == CTRL_WRAPPER_FREE_STACK)
	{
		return CTRL_WRAPPER_FOUR_ARGS;
	}
	/* The original RemoteJoy hook uses the three-argument call at +8. */
	if((code[CTRL_WRAPPER_LEGACY] & MIPS_OPCODE_MASK) == MIPS_OPCODE_JAL)
	{
		return CTRL_WRAPPER_LEGACY;
	}
	return CTRL_WRAPPER_UNKNOWN;
}

#endif
