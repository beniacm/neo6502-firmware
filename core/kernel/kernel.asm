; ***************************************************************************************
; ***************************************************************************************
;
;      Name :      kernel.asm
;      Authors :   Paul Robson (paul@robsons.org.uk)
;      Date :      23rd November 2023
;      Reviewed :  No
;      Purpose :   Monitor main program
;
; ***************************************************************************************
; ***************************************************************************************

	* = $fc00

; ***************************************************************************************
;
;							Access the message control port
;
; ***************************************************************************************

	ControlPort = $FF00

	DCommand = ControlPort+0
	DFunction = ControlPort+1
	DError = ControlPort+2
	DStatus = ControlPort+3
	DParameters = ControlPort+4
	DTopOfStack = ControlPort+12

	Test = 1

start
	cld 									; set up
	sei
	ldx 	#$ff
	txs

	lda 	#41 							; Esc (USB key code 41) held down:
	sta 	DParameters 					; no autoexec.neo
	jsr 	KSendMessage
	.byte 	1,2
	jsr 	KWaitMessage
	lda 	DParameters
	bne 	NoAutoExec

	lda 	#AutoExec & $FF 				; load BASIC, then autoexec.neo if
	sta 	DParameters 					; there is one: a .neo program runs
	lda 	#AutoExec >> 8 					; (no start-up beep)
	sta 	DParameters+1
	lda 	#$FF 							; no .neo: load to graphics memory
	sta 	DParameters+2
	sta 	DParameters+3
	jsr 	KChainBasicProgram 				; nothing happens if it is missing
	jmp 	(0)								; start BASIC.

NoAutoExec:
	jsr 	KSendMessage  					; call "Load BASIC"
	.byte 	1,3
	jsr 	KWaitMessage
	jmp 	(0)								; and start it.

AutoExec:
	.byte 	12
	.text 	"autoexec.neo"

	.include 	"support.asm"

	* = ControlPort
	.word 	0,0,0,0,0,0,0,0

	.include "build/_vectors.inc"
	
	* = $FFFA
	.word 	start
	.word 	start
	.word 	start
