; BENCH.COM - measures how much work the emulated CPU does in about 5 seconds.
; Use it to compare the CPU cores: run it with cycles = max.
; Build: nasm -f bin -o BENCH.COM bench.asm
cpu 386
org 100h
start:
  cld
  mov dx,text
  mov ah,9
  int 21h
  push ds
  xor ax,ax
  mov ds,ax
  mov eax,[46Ch]
.edge:
  sti
  cmp eax,[46Ch]
  je .edge
  mov ebp,[46Ch]
  add ebp,91              ; 91 timer ticks = 5.0 s
  pop ds
  xor edi,edi             ; rounds
round:
  ; integer work: a random generator, table reads and writes, branches, calls
  mov cx,2000
  mov eax,12345678h
.loop:
  imul eax,eax,1103515245
  add eax,12345
  mov ebx,eax
  shr ebx,20
  and bx,0FFCh
  mov edx,[table+bx]
  add edx,eax
  mov [table+bx],edx
  test dl,1
  jz .even
  call odd
.even:
  dec cx
  jnz .loop
  mov si,table
  mov di,table+2048
  mov cx,512
  rep movsd
  inc edi
  and edi,0FFFFh
  inc dword [rounds]
  push ds
  xor ax,ax
  mov ds,ax
  cmp ebp,[46Ch]
  pop ds
  ja round
  mov eax,[rounds]
  mov di,number_end
  mov ebx,10
.digit:
  xor edx,edx
  div ebx
  add dl,'0'
  dec di
  mov [di],dl
  test eax,eax
  jnz .digit
  mov dx,di
  mov ah,9
  int 21h
  ; also leave the result in a file
  mov ah,3Ch
  xor cx,cx
  mov dx,file
  int 21h
  jc .key
  mov bx,ax
  mov cx,number_end
  sub cx,di
  mov dx,di
  mov ah,40h
  int 21h
  mov ah,3Eh
  int 21h
.key:
  cmp byte [80h],0        ; any parameter: do not wait for a key
  jne .end
  mov ah,8
  int 21h
.end:
  mov ax,4C00h
  int 21h
odd:
  xor edx,5A5A5A5Ah
  rol edx,3
  ret
text db "CPU test, 5 seconds. Higher is better.",13,10,"Score: $"
file db "BENCH.TXT",0
number times 10 db 0
number_end db 13,10,"Press a key.",13,10,"$"
align 4
rounds dd 0
table:
  times 8192 db 55h
