; Sums 1 to 5 and stores it in MEM[1024].
      ADDI R1 R0 0     ; total
      ADDI R2 R0 1     ; i
      ADDI R3 R0 6     ; stop when i = 6
loop: ADD  R1 R1 R2    ; total += i
      ADDI R2 R2 1     ; i += 1
      BNE  R2 R3 loop  ; taken 4 times
      ADDI R4 R0 1024
      SW   R1 R4 0     ; MEM[1024] = 15
