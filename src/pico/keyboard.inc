/* PicoDrive keyboard protocol; see ORIGIN.md and COPYING.picodrive. */
static unsigned PicoRead8_pico_kb(unsigned a)
{
  unsigned d = 0;
  if (!s.keyboard) {
    (void)0;
    return d;
  }

  s.kb.has_read = 1;

  unsigned key_shift = (s.key & 0xff00) >> 8;
  unsigned key = (s.key & 0x00ff);

  // The Shift key requires 2 key up events to be registered:
  // SHIFT_UP_HELD_DOWN to allow the game to register the key down event
  // for the next held down key(s), and SHIFT_UP when the Shift key
  // is no longer held down.
  //
  // For the second key up event, we need to
  // override the parsed key code with PEVB_KBD_SHIFT,
  // otherwise it will be zero and the game won't clear its Shift key state.
  unsigned key_code = (key_shift
      && !key
      && s.kb.key_state != PKEY_UP
      && s.kb.shift_state != PSHIFT_UP_HELD_DOWN)
    ? key_shift
    : s.kb.shift_state == PSHIFT_UP ? 0x12 : key;
  unsigned key_code_7654 = (key_code & 0xf0) >> 4;
  unsigned key_code_3210 = (key_code & 0x0f);
  switch(s.kb.i) {
    case 0x0: d = 1; // m5id
      break;
    case 0x1: d = 3; // m6id
      break;
    case 0x2: d = 4; // data size
      break;
    case 0x3: d = 0; // pad1 rldu
      break;
    case 0x4: d = 0; // pad2 sacb
      break;
    case 0x5: d = 0; // pad3 rxyz
      break;
    case 0x6: d = 0; // l&kbtype
      break;
    case 0x7: // cap/num/scr
      if (s.kb.active) {
        if (key == 0x58 && s.kb.has_caps_lock == 1) {
          s.kb.caps_lock = s.kb.caps_lock == 4 ? 0 : 4;
          s.kb.has_caps_lock = 0;
        }
        d = s.kb.caps_lock;
      }
      break;
    case 0x8:
      d = 6;
      if (s.kb.active) {
        if (key) {
          s.kb.key_state = PKEY_DOWN;
        }
        if (!key) {
          s.kb.key_state = !s.kb.key_state ? 0 : (s.kb.key_state + 1) % (PKEY_UP + 1);
          s.kb.start_time_keydown = 0;
        }
        if (key_shift && !key) {
          if (s.kb.shift_state < PSHIFT_RELEASED_HELD_DOWN) {
            s.kb.shift_state++;
          }
          s.kb.start_time_keydown = 0;
        }
        if (!key_shift) {
          s.kb.shift_state = !s.kb.shift_state ? 0 : (s.kb.shift_state + 1) % (PSHIFT_UP + 1);
        }

        if (s.kb.key_state == PKEY_DOWN || s.kb.shift_state == PSHIFT_DOWN) {
          if (s.kb.start_time_keydown == 0) {
            d |= 8; // Send key down a.k.a. make
            s.kb.time_keydown = 0;
            s.kb.start_time_keydown = pico_milliseconds();
           if (s.kb.key_state == PKEY_DOWN)
              (void)0;
           else
              (void)0;
          }
          // Simulate key repeat while held down a.k.a. typematic
          s.kb.time_keydown = pico_milliseconds() - s.kb.start_time_keydown;
          if (s.kb.time_keydown > 350
                  // Modifier keys don't have typematic
                  && key_code != 0x58
                  && key_code != 0x12) {
            d |= 8; // Send key down a.k.a. make
           if (s.kb.key_state == PKEY_DOWN)
              (void)0;
           else
              (void)0;
          }
          // Must register key up while typematic not active (expected by Kibodeu Piko)
          if ((d & 8) == 0) {
            d |= 1; // Send key up a.k.a. break
          }
        }
        if (s.kb.key_state == PKEY_UP
            || s.kb.shift_state == PSHIFT_UP_HELD_DOWN
            || s.kb.shift_state == PSHIFT_UP) {
          d |= 1; // Send key up a.k.a. break
          s.kb.start_time_keydown = 0;
           if (s.kb.key_state == PKEY_UP)
              (void)0;
           else
              (void)0;
        }
      }
      break;
    case 0x9: d = key_code_7654; // data 7654
      break;
    case 0xa: d = key_code_3210; // data 3210
      break;
    case 0xb: d = 0; // ?
      break;
    case 0xc: d = 0; // ?
      break;
    default:
      d = 0;
      break;
  }

  if (s.kb.neg) {
      d |= 0xfffffff0;
  }

  (void)0;
  return d;
}

static unsigned PicoRead16_pico_kb(unsigned a)
{
  unsigned d = s.kb.mem;

  (void)0;
  return d;
}

static void PicoWrite8_pico_kb(unsigned a, unsigned d)
{
  (void)0;

  switch(d) {
    case 0x0:
      s.kb.neg = 0;
      s.kb.i++;
      break;
    case 0x20:
      s.kb.neg = 1;
      if (s.kb.has_read == 1) {
        s.kb.i++;
      }
      break;
    case 0x40:
      break;
    case 0x60:
      s.kb.mode = !s.kb.mode;
      s.kb.i = 0;
      s.kb.has_read = 0;
      break;
    default:
      break;
  }

  s.kb.mem = (s.kb.mem & 0xff00) | d;
}

static void PicoWrite16_pico_kb(unsigned a, unsigned d)
{
  (void)0;

  s.kb.mem = d;
}
