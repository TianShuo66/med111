#ifndef _MED_RFID_H_
#define _MED_RFID_H_

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t     card_id[4];
    uint16_t    user_id;
    const char *name;
    uint8_t     auth_level;
} med_auth_card_t;

typedef void (*med_rfid_auth_cb_t)(bool ok, uint16_t user_id, const char *name);

void med_rfid_init(void);
void med_rfid_set_callback(med_rfid_auth_cb_t cb);
const med_auth_card_t *med_rfid_lookup(const uint8_t card_id[4]);

#ifdef __cplusplus
}
#endif

#endif /* _MED_RFID_H_ */
