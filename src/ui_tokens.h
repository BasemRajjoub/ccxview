/* ui_tokens.h -- the look's numbers, in one place. Unscaled px: callers multiply by the UI scale. */
#ifndef UI_TOKENS_H
#define UI_TOKENS_H

#define UIT_RADIUS       4     /* corner radius of every control: buttons, chips, combos, fields, segments */
#define UIT_GAP          16    /* a gap or divider on the top bar (Tidy controls) */
#define UIT_GAP_CLASSIC  24    /* the same without Tidy controls */
#define UIT_PAD_XS       2     /* inset of a segment's fill, of a classic chip */
#define UIT_PAD_S        4     /* text inset in a chip or cell */
#define UIT_PAD          6     /* inner padding: slider ends, hairline inset */
#define UIT_PAD_L        10    /* text inset in a slider track */
#define UIT_ROW_PAD      10    /* a row is the font size + this */
#define UIT_LABEL_W      88    /* the sidebar's label column */
#define UIT_LABEL_MIN_W  40
#define UIT_VALUE_W      44    /* the value readout right of a classic slider */
#define UIT_CHIP_PAD     24    /* a wrapping chip is its text + this */
#define UIT_ICON_BTN_W   24    /* an icon-only button */
#define UIT_ICON_MENU_W  28    /* an icon-only menu (and a list row's icon button) */
#define UIT_MORE_W       44    /* the top bar's overflow button */

/* top bar: the standard cell widths (Tidy controls); wider cells round up to UIT_TB_STEP */
#define UIT_TB_WIDTHS    { 48, 64, 80, 96, 128, 160, 192 }
#define UIT_TB_STEP      64
/* a registry entry on the top bar: its text + this */
#define UIT_TB_BOOL_PAD  30
#define UIT_TB_ENUM_PAD  40
#define UIT_TB_NUM_PAD   80
#define UIT_TB_NUM_MIN_W 130
#define UIT_TB_BTN_PAD   26

#endif
