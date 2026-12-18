// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      sound.h
//      Authors :   Paul Robson (paul@robsons.org.uk)
//      Date :      21st November 2023
//      Reviewed :  No
//      Purpose :   Audio support for Neo6502
//
// ***************************************************************************************
// ***************************************************************************************

#ifndef _XSOUND_H
#define _XSOUND_H

#define SOUND_CHANNELS_MAX (4) 												// Channels with a queue of notes
#define SOUND_VOICES (8)  													// Voices (the channels are the first of them)
#define SOUND_QUEUE_SIZE (32)

#define SOUNDTYPE_SQUARE (0)
#define SOUNDTYPE_NOISE (1)

typedef struct _sound_queue_item {
	uint16_t frequency;
	uint16_t timeCS;
	int16_t slide;
	uint8_t  type;
	uint8_t volume;
} SOUND_QUEUE_ELEMENT;

typedef struct _sound_channel {
	uint8_t currentType;
	int  currentFrequency;
	int  currentSlide;
	int  currentVolume;
	bool isPlayingNote;
	int  tick50Remaining;
	int  queueCount;
	SOUND_QUEUE_ELEMENT queue[SOUND_QUEUE_SIZE];
} SOUND_CHANNEL;

typedef struct _sound_update {
	int frequency;
	int slide;
	int timeCS;
	int type;
	int volume;
} SOUND_UPDATE;

void SNDInitialise(void);
int SNDGetSampleFrequency(void);
uint8_t SNDHdmiSound(uint8_t request,uint8_t *report);                      // Sound over HDMI: 0 off, 1 on, else
uint8_t SNDBuzzer(uint8_t request);                                         // The audio socket and buzzer: 0 off, 1 on, else leave; returns it
                                                                            // as it is; returns it, 6 bytes of report

int SNDGetChannelCount(void);
int16_t SNDGetNextSample(void);  											// -127..127, as it used to be
int16_t SNDGetNextSample16(void);  											// -32767..32767
uint32_t SNDGetNextSampleStereo(void);  									// Left in the low word, right in the high
uint32_t SNDLock(void);  													// Hardware: keep the sample routine out,
void SNDUnlock(uint32_t lock);  											// and let it in again
void SNDSampleTime(uint8_t *report);  										// Hardware: its mean and longest time
void SNDVoiceOff(uint8_t voice);
uint8_t SNDVoicePlay(uint8_t *p);
uint8_t SNDVoiceRelease(uint8_t voice);
uint8_t SNDVoiceSet(uint8_t voice,uint8_t what,uint16_t value);
uint8_t SNDSong(uint8_t *p);
void SNDSettings(uint8_t *p);
void SNDUpdateSoundChannel(uint8_t channel,SOUND_CHANNEL *c);

void SNDManager(void);
void SNDMuteAllChannels(void);
void SNDResetAll(void);
uint8_t SNDResetChannel(int channel);
uint8_t SNDPlay(int channelID,SOUND_UPDATE *u);
void SNDStartup(void);
int SNDGetNoteCount(int channelID);

uint8_t SFXPlay(int channelID,int effect);

uint8_t RSDSetRegisters(uint16_t address);                                  // Retro (one bit) sound
void RSDReset(void);
int RSDGetSample(void);

void IRQSetFrameInterrupt(bool on);                                         // Frame interrupt
void IRQFrameTick(void);
void IRQAcknowledge(void);
void CPUSetIRQLine(bool on);                                                // true pulls IRQ low
uint32_t CPUGetCycleCount(void);                                            // 6502 cycles run
uint32_t TMRReadMicroseconds(void);
#endif

// ***************************************************************************************
//
//		Date 		Revision
//		==== 		========
//
// ***************************************************************************************
