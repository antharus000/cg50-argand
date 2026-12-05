/*
 * ui: the list, editor, plot, info and error screens, as one state machine around
 * a single GetKey. The screen is fully redrawn after every GetKey return.
 */
#ifndef UI_H
#define UI_H

/* Runs until the OS leaves the add-in through the MENU key; never returns. */
void ui_run(void);

#endif
