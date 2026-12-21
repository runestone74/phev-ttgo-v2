/*
 * phev_v2_mesh - line-based text protocol between the car module and a stock
 * Meshtastic node (Serial Module, TEXTMSG mode). Shared byte-for-byte with phev-hass-v2.
 *   car  -> mesh: "PHEV S bat=<0..100|?> chg=<0|1> rem=<min> hvac=<0|1> mode=<off|cool|heat|defrost> t=<min> v12=<mV|?> lk=<0|1>\n"
 *   car  -> mesh: "PHEV A <cmd> ok\n" | "PHEV A <cmd> err=<pin|car|badcmd>\n"
 *   mesh -> car : "[prefix]PHEV C [pin=<PIN> ]<cmd>"
 */
#ifndef PHEV_V2_MESH_H
#define PHEV_V2_MESH_H

#include <stddef.h>
#include "phev_v2_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PHEV_MESH_MAX_LINE 100
#define PHEV_MESH_CMD_NAME_LEN 16

typedef enum {
    PHEV_MESH_OK = 0,
    PHEV_MESH_IGNORED, /* line does not contain "PHEV C " */
    PHEV_MESH_BAD_PIN,
    PHEV_MESH_BAD_CMD,
} phev_v2_mesh_result_t;

typedef enum {
    PHEV_MESH_CMD_NONE = 0,
    PHEV_MESH_CMD_HEAT,
    PHEV_MESH_CMD_COOL,
    PHEV_MESH_CMD_DEFROST,
    PHEV_MESH_CMD_OFF,
    PHEV_MESH_CMD_LIGHTS_ON,
    PHEV_MESH_CMD_LIGHTS_OFF,
    PHEV_MESH_CMD_PARKING_ON,
    PHEV_MESH_CMD_PARKING_OFF,
    PHEV_MESH_CMD_STATUS,
    PHEV_MESH_CMD_REBOOT,
    PHEV_MESH_CMD_SLEEP,
} phev_v2_mesh_kind_t;

typedef struct {
    phev_v2_mesh_kind_t kind;
    char name[PHEV_MESH_CMD_NAME_LEN]; /* command token as received (truncated), "?" if none */
    phev_v2_cmd_list_t car;            /* car commands to execute (empty for status/reboot/sleep) */
} phev_v2_mesh_cmd_t;

/* Returns length (excluding NUL, including trailing '\n') or -1 on overflow / bad args. Always < 100. */
int phev_v2_mesh_encode_status(const phev_v2_status_t *st, char *buf, size_t cap);
/* err == NULL or "" -> "ok". Returns length or -1. */
int phev_v2_mesh_encode_ack(const char *cmd, const char *err, char *buf, size_t cap);
/* expected_pin NULL/"" disables the PIN check. */
phev_v2_mesh_result_t phev_v2_mesh_parse_line(const char *line, const char *expected_pin, phev_v2_mesh_cmd_t *out);
bool phev_v2_mesh_needs_car(phev_v2_mesh_kind_t kind);
const char *phev_v2_mesh_result_err(phev_v2_mesh_result_t r); /* "pin", "badcmd", NULL */

#ifdef __cplusplus
}
#endif
#endif
