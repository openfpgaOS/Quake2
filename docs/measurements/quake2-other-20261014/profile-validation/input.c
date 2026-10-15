
#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#define OF_BTN_SELECT 1u
#define OF_BTN_L1 2u
#define OF_BTN_R1 4u
static int ofq2_profile_chord, toggles;
static uint32_t ofq2_profile_suppressed;
static struct { uint32_t buttons; } pad;
static void OFQ2_GPUProfileToggle(void) { toggles++; }
static uint32_t filtered(uint32_t incoming) { uint32_t buttons;pad.buttons=incoming;
	buttons = pad.buttons;
#if OFQ2_GPU_PROFILE
	/* Reuse this input sample; no additional hardware poll. Release any game
	 * keys already held when the chord is completed, then suppress its keys. */
	uint32_t chord_mask = OF_BTN_SELECT | OF_BTN_L1 | OF_BTN_R1;
	int chord = (buttons & chord_mask) == chord_mask;
	if (chord && !ofq2_profile_chord) OFQ2_GPUProfileToggle();
	ofq2_profile_chord = chord;
	ofq2_profile_suppressed &= buttons;
	if (chord) ofq2_profile_suppressed = chord_mask;
	buttons &= ~ofq2_profile_suppressed;
#endif
return buttons; }
int main(void) {
    assert(filtered(6)==6 && toggles==0);
    assert(filtered(7)==0 && toggles==1);
    assert(filtered(7)==0 && toggles==1);
    assert(filtered(6)==0 && toggles==1); /* suppress until each key released */
    assert(filtered(4)==0 && toggles==1);
    assert(filtered(0)==0 && toggles==1);
    assert(filtered(6)==6 && toggles==1);
    assert(filtered(7)==0 && toggles==2);
    assert(filtered(8)==8 && toggles==2); /* unrelated game key survives */
    puts("PASS: chord edge, hold, staggered release, repeat, other buttons");
}
