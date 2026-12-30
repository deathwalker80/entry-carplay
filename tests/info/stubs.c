/* link stubs for the AirPlay /info test: the car's pieces are not needed */
#include "cp.h"
int car_audio_ready(void) { return 0; }
int car_audio_start(void) { return 0; }
void car_audio_stop(void) {}
int display_child_open(unsigned w, unsigned h) { (void)w; (void)h; return -1; }
void display_child_au(const unsigned char* p, unsigned pn, const unsigned char* au, unsigned an, int key)
{ (void)p; (void)pn; (void)au; (void)an; (void)key; }
void display_child_close(void) {}
int display_child_gave_up(void) { return 0; }
void knob_forward(int on) { (void)on; }
void volume_bar_hide(void) {}
void knob_start(void) {}
void knob_stop(void) {}
int source_held(int which) { (void)which; return 0; }
int source_muted(void) { return 0; }
int source_taken(int which) { (void)which; return 0; }
int source_refused(int which) { (void)which; return 0; }
void source_want(int which, int on) { (void)which; (void)on; }
void source_input(long long at, int to_idrive) { (void)at; (void)to_idrive; }
void source_screen(long long at) { (void)at; }
void source_call(int on) { (void)on; }
void touch_start(void) {}
void touch_stop(void) {}
void ui_state(const char* word) { (void)word; }
