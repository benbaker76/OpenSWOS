/*
 * Amiga SWOS RE Project
 * SWOS Amiga C/68000 Reversed by Ben Baker (https://github.com/benbaker76)
 * SWOS DOS Reversed by Zlatko Karakaš (https://github.com/zlatkok)
 */
#ifndef INPUT_TEXT_H
#define INPUT_TEXT_H

typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef signed char int8_t;
typedef short int16_t;
typedef int int32_t;

/* Forward declaration */
struct MenuEntry;

/* ---- PrintFormatted ----
 * Format-string printer with %0..%6 decimal substitution and %a/%b/%c string substitution.
 * fmt:  format string
 * out:  output buffer
 * nums: array of 7 uint16_t values (mapped to %0..%6)
 * strA/strB/strC: strings for %a, %b, %c
 */
void PrintFormatted(const uint8_t *fmt, uint8_t *out,
                     uint16_t n0, uint16_t n1, uint16_t n2, uint16_t n3,
                     uint16_t n4, uint16_t n5, uint16_t n6,
                     const uint8_t *strA, const uint8_t *strB, const uint8_t *strC);

/* ---- InputText ----
 * Interactive text editor using the menu system keyboard.
 * maxLenPlus1: max input length + 1 (for nul terminator), must be <= 99
 * entry: current menu entry (string type, fg field = string ptr)
 * Returns: 0 = committed (enter/fire), 1 = cancelled (escape)
 */
uint16_t InputText(uint16_t maxLenPlus1, uint8_t *entry);

/* SDL: the next InputText calls take the characters themselves -- small letters, symbols --
 * for a password (src/input_sdl.c, SDL's text input); `shown` 0 draws each as '*'. The
 * string is the characters as typed; the entry should draw it masked after (the menu font
 * has capitals only). Off again with on 0. */
void InputText_SetRaw(int32_t on, int32_t shown);

/* ---- InsertCharacter ----
 * Inserts a character at pos in inMenuKeyboardBuffer, shifting right.
 * pos: pointer within inMenuKeyboardBuffer
 * ch: character to insert
 */
void InsertCharacter(uint8_t *pos, uint8_t ch);

/* ---- InputTextDeleteCharAtCursor ----
 * Deletes the character at pos, shifting left.
 */
void InputTextDeleteCharAtCursor(uint8_t *pos);

/* ---- InputTextFilterKey ----
 * Filters currentKey to allowed charset (A-Z, 0-9, control chars).
 * Returns: the key if allowed, 0 if not allowed.
 */
uint16_t InputTextFilterKey(void);

/* SDL: while a field is typed in, `fn` hears its text once the typing rests (120 ms) and the text is
 * another than it last heard -- a list filtered as its filter is typed. NULL: nobody. It may draw the menu again: the field is then drawn with the cursor in it. */
void InputText_OnTyped(void (*fn)(const char *text));
/* SDL: such a field ends with a click beside it, as with ENTER; the click does nothing else.
 * 1 when the last field ended so: the cursor is best left in the field. */
int32_t InputText_EndedByClick(void);

/* The last InputText was ended with TAB (committed, as ENTER): a form goes on to its next field. */
int32_t InputText_EndedByTab(void);

#endif
