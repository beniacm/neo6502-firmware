// ***************************************************************************************
// ***************************************************************************************
//
//      Name :      graphics.h
//      Authors :   Paul Robson (paul@robsons.org.uk)
//      Date :      21st November 2023
//      Reviewed :  No
//      Purpose :   Graphics mode manager include
//
// ***************************************************************************************
// ***************************************************************************************

#ifndef _GRAPHICS_H
#define _GRAPHICS_H

#define MAXCONSOLEWIDTH  	(53) 	 											// Console size (graphics.cpp), the
#define MAXCONSOLEHEIGHT  	(30)												// row length of consoleMemory
#define MAXGRAPHICSMEMORY 	(320 * 240)  										// Max byte memory , graphics
#define MAXCONSOLEMEMORY 	(MAXCONSOLEWIDTH * MAXCONSOLEHEIGHT)				// Console text cells. (Was 80 x 31:
																				// nothing reads past xCSize, yCSize.)
struct GraphicsMode {
	uint16_t xCSize,yCSize;														// Max size of console (chars)
	uint16_t xGSize,yGSize;														// Size of console (pixels) [0,0 = no graphics]
	uint8_t  fontWidth,fontHeight;  											// Font size in pixels.
	uint8_t  xCursor,yCursor;  													// Cursor position
	uint8_t  foreCol,backCol;  													// Current colours
	uint8_t *graphicsMemory;  													// graphics memory
	uint16_t *consoleMemory;  									  				// console memory.
	uint8_t  isExtLine[MAXCONSOLEHEIGHT]; 										// True if console is extended line.
	uint8_t  isCursorVisible;													// True if cursor visible.
};

extern struct GraphicsMode gMode;

void RNDSetPalette(uint8_t colour,uint8_t r,uint8_t g,uint8_t b); 				// Implementation specific.
int  RNDGetFrameCount(void);

void RSCReset(void);  														// Retro (PET / C64) screens.
uint8_t RSCSetRegisters(uint16_t address);
void RSCUpdate(bool force);
void RSCSync(void);
void RSCTouch(void);
bool RSCConsoleActive(void);
bool RSCConsoleWrite(int c);
bool RSCConsoleSetCursor(uint8_t x,uint8_t y,uint8_t *error);
bool RSCConsoleGetCursor(uint8_t *x,uint8_t *y);
void RSCConsoleSize(uint8_t *width,uint8_t *height);
uint16_t RSCHiresRegisters(void);  												// Mode 7: 80 x 60 text, 640 x 480
uint16_t RSCLayerRegisters(void);  												// Modes 8 and 9: layers and objects
bool RSCLayerMode(void);
const uint8_t *RSCLayerFont(void);
int RNDLayerState(void);
void RNDLayerRestored(void);
void CONRepaint(void);
bool RSCHiresCursor(int *col,int *row);
int RSCRasterLine(void);
uint8_t RSCHiresFontByte(uint8_t code,int line);
void RSCHiresLine(int y,uint8_t *pix);
void RNDStartMode0(struct GraphicsMode *gMode);

void GFXSetMode(int Mode);  													// General.g
void GFXDefaultPalette(void);
void GFXResetDefaults(void);
void GFXSetDefaults(uint8_t *cmd);
void GFXSetColour(uint8_t colour);
void GFXSetPalette(uint8_t colour,uint8_t r,uint8_t g,uint8_t b); 
void GFXGetPalette(uint8_t colour,uint8_t *r,uint8_t *g,uint8_t *b);
void GFXGraphicsCommand(uint8_t cmd,uint8_t *data);
void GFXFastLine(struct GraphicsMode *gMode,int x, int y, int x2, int y2);
void GFXPlotPixel(struct GraphicsMode *gMode,int x,int y);
void GFXPlotPixelChecked(struct GraphicsMode *gMode,int x,int y);
void GFXEllipse(struct GraphicsMode *gMode,int x1,int y1,int x2,int y2,int useSolidFill);
int GFXFindImage(int type,int id);
uint8_t GFXGetDrawSize(void);
void GFXSetDrawColour(uint8_t colour);
void GFXSetSolidFlag(uint8_t isSolid);
void GFXSetDrawSize(uint8_t size);
void GFXSetFlipBits(uint8_t flip);

#endif

// ***************************************************************************************
//
//		Date 		Revision
//		==== 		========
//
// ***************************************************************************************
