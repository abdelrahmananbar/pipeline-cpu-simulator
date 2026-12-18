; A jump flushes the instruction fetched
; right after it.
      ADDI R1 R0 1
      J    skip
      ADDI R1 R0 99    ; flushed: R1 stays 1
skip: ADDI R2 R1 1     ; R2 = 2
