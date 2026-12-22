#include "button.h"

enum { DEBOUNCE_MS = 20 };

typedef struct {
  uint32_t changed;
  bool sampled;
  bool raw;
  bool ready;
} key_t;

static key_t left, right, hazard;

/* 每个键都要先稳定释放一次。按住上电和一直按住都不会重复触发。 */
static bool new_press(key_t *key, int level, uint32_t now) {
  if (level < 0) {
    /* An unknown level is neither a press nor a release. Re-arm on a real release. */
    *key = (key_t){0};
    return false;
  }
  bool raw = level != 0;
  if (!key->sampled || key->raw != raw) {
    key->sampled = true;
    key->raw = raw;
    key->changed = now;
    return false;
  }
  if (now - key->changed < DEBOUNCE_MS)
    return false;
  if (!raw) {
    key->ready = true;
    return false;
  }
  if (!key->ready)
    return false;
  key->ready = false;
  return true;
}

request_t button_step(uint32_t now, int s2, int s3, int s4) {
  bool left_down = new_press(&left, s2, now);
  bool right_down = new_press(&right, s3, now);
  bool hazard_down = new_press(&hazard, s4, now);

  /* 先更新全部按键，再仲裁。双闪优先，左右同时按下保持原状态。 */
  if (hazard_down)
    return TOGGLE_HAZARD;
  if (left_down && right_down)
    return NO_REQUEST;
  if (left_down)
    return REQUEST_LEFT;
  if (right_down)
    return REQUEST_RIGHT;
  return NO_REQUEST;
}
