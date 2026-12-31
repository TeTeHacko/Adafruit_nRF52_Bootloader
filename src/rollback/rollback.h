// Return to the previous application after a failed self-update (APP_ROLLBACK).
#ifndef ROLLBACK_H_
#define ROLLBACK_H_

// Copies the previous application back if the last update died: overwritten half way,
// or reset before it confirmed itself. Call it before anything looks at the application,
// but not when the user asks for DFU. Does nothing without a record of an update.
void rollback_restore_if_due(void);

// Right before the jump into a valid application: if this is the first start of a new
// one, notes that and starts the watchdog that ends an unconfirmed trial.
void rollback_before_app(void);

#endif
