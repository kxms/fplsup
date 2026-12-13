#ifndef AUX_RESIDENT_INSTALL_H
#define AUX_RESIDENT_INSTALL_H
#include <stdint.h>
/* Trusted cold-package journal span; loader-serialized, before callbacks open.
 * Does not allocate/free, edit the journal, or uninstall permanent entries. */
int aux_resident_install(uint32_t journal,uint32_t journal_bytes);
extern volatile uint32_t aux_resident_install_diag[8];
extern volatile uint32_t aux_resident_journal_diag[6];
#endif
