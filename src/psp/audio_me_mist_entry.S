    .bss
    .balign 64
.LmistStack:
    .space 16384
.LmistStackEnd:

    .section .text.PspAudioMe_MistEntry, "ax", @progbits
    .set noreorder
    .global PspAudioMe_MistEntry
    .type PspAudioMe_MistEntry, @function
PspAudioMe_MistEntry:
    # preserve the firmware stack across the mixer call
    move    $t0, $sp
    la      $sp, .LmistStackEnd
    addiu   $sp, $sp, -32
    sw      $t0, 16($sp)
    sw      $ra, 20($sp)
    jal     PspAudioMe_MistRun
    nop
    lw      $ra, 20($sp)
    lw      $sp, 16($sp)
    # restore the firmware frame before returning through MIST
    j       meMistFinish
    nop
    .size PspAudioMe_MistEntry, . - PspAudioMe_MistEntry
