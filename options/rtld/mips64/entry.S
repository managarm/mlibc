#include "mlibc-asm/helpers.h"

    .abicalls
    .set noreorder

PROC_START(__start)
    bal 1f
    nop
1:
    # Load gp.
    .cpsetup $ra, $zero, 1b

    move $ra, $zero
    move $fp, $zero

    lui    $t9, %hi(%neg(%gp_rel(relocateSelf)))
    daddiu $t9, $t9, %lo(%neg(%gp_rel(relocateSelf)))
    dsubu  $t9, $gp, $t9

    jalr $t9
    nop
	

	move $a0, $sp

    dla $t9, interpreterMain
    jalr $t9
    nop

	jr $v0
    nop
PROC_END(__start)

GNU_STACK_NOTE()
