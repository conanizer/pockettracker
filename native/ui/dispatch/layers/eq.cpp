// The EQ EDITOR: one slot's three bands, raised from any cell that names a slot. Lets START and SELECT
// through. ⚠️ currentScreen still names the screen underneath: never read its cursor.

#include "ui/dispatch/dispatch_common.h"

#include <algorithm>

namespace pt::ui {

GestureResult InputDispatcher::eq_layer(Gesture g) {
    switch (g) {
        // UP/DOWN walk the band's parameters. ⚠️ LEFT/RIGHT change BAND keeping the PARAM, so one
        // parameter sweeps across all three bands.
        case Gesture::DPAD_UP:    eq_move_cursor(0, -1); break;
        case Gesture::DPAD_DOWN:  eq_move_cursor(0, +1); break;
        case Gesture::DPAD_LEFT:  eq_move_cursor(-1, 0); break;
        case Gesture::DPAD_RIGHT: eq_move_cursor(+1, 0); break;

        case Gesture::A_UP:    eq_edit(pt::ui::increment_fast); break;
        case Gesture::A_DOWN:  eq_edit(pt::ui::decrement_fast); break;
        case Gesture::A_LEFT:  eq_edit(pt::ui::decrement); break;
        case Gesture::A_RIGHT: eq_edit(pt::ui::increment); break;

        // A+B resets the param: FREQ 0x80 (≈450 Hz), GAIN 120 (0 dB), Q 0x80. TYPE has no default.
        case Gesture::A_B: eq_edit(pt::ui::on_a_b); break;

        // ⚠️ B closes on its RELEASE (`defer_b_to_release`), so a B+LEFT/RIGHT can still claim it.
        case Gesture::B: close_eq_editor(); break;

        case Gesture::B_LEFT:  eq_step_slot(-1); break;
        case Gesture::B_RIGHT: eq_step_slot(+1); break;

        // Stops an audition only when an instrument raised the editor, the one case one rings underneath.
        case Gesture::STOP_PREVIEW:
            if (s_.eq.caller.kind == EqCallerContext::Kind::INSTRUMENT) host_.stop_preview();
            break;

        // The transport and the audition are how an edit is heard while it is dialled.
        case Gesture::START:
        case Gesture::A_START:
        case Gesture::SELECT:
            return GestureResult::PASS;

        // A plain A included: the editor's vocabulary is A+DPAD, A+B and B.
        default: break;
    }
    return GestureResult::TAKEN;
}

void InputDispatcher::eq_edit(InputAction (*fn)(const CursorContext&)) {
    EqState es{*s_.project};
    es.slotIndex = s_.eq.slotIndex;
    es.cursorRow = s_.eq.cursorRow;
    es.caller    = s_.eq.caller;

    const CursorContext ctx = eq_.cursor_context(es);
    const InputAction   act = fn(ctx);
    if (changes_nothing(act, ctx)) return;
    const EqInputResult r =
        eq_.handle_input(host_.edit_project(), s_.eq.slotIndex, s_.eq.cursorRow, act);

    if (r.eqBandChanged) {
        // Not mark_modified(): it would re-push all 128 EQ slots per key repeat under MIXER/EFFECTS.
        push_eq_band_to_engine();
    }
}

void InputDispatcher::eq_step_slot(int delta) {
    // ⚠️ CLAMPS at 0 and 127 where every other B+LEFT/RIGHT wraps: wrapping would silently re-point
    // the cell at an unrelated curve.
    const int newSlot = std::clamp(s_.eq.slotIndex + delta, 0, 127);
    if (newSlot == s_.eq.slotIndex) return;
    s_.eq.slotIndex = newSlot;
    s_.eq.cursorRow = EqModule::snap_cursor_row(*s_.project, newSlot, s_.eq.cursorRow);
    apply_caller_eq_slot_change(newSlot);
}

void InputDispatcher::open_eq_editor(int slot, EqCallerContext caller) {
    s_.eq           = EqEditorState{};
    s_.eq.isOpen    = true;
    s_.eq.slotIndex = std::clamp(slot, 0, 127);
    s_.eq.cursorRow = 0;   // BAND 1, TYPE — the top-left cell, every time
    s_.eq.caller    = caller;
}

void InputDispatcher::eq_move_cursor(int d_band, int d_param) {
    const int band  = std::clamp(s_.eq.cursor_band() + d_band, 0, 2);
    const int line  = std::clamp(eq_screen_line(s_.eq.cursor_param()) + d_param, 0, 3);
    s_.eq.cursorRow = EqModule::snap_cursor_row(*s_.project, s_.eq.slotIndex, band * 4 + kEqScreenOrder[line]);
}

void InputDispatcher::apply_caller_eq_slot_change(int new_slot) {
    Project& p = host_.edit_project();

    // Writes the slot back to the cell that raised the editor.
    switch (s_.eq.caller.kind) {
        case EqCallerContext::Kind::MASTER:
            p.masterEqSlot = new_slot;
            host_.set_master_eq_slot(new_slot);
            break;
        case EqCallerContext::Kind::REVERB_IN:
            p.reverbInputEq = new_slot;
            host_.set_reverb_input_eq(new_slot);
            break;
        case EqCallerContext::Kind::DELAY_IN:
            p.delayInputEq = new_slot;
            host_.set_delay_input_eq(new_slot);
            break;
        case EqCallerContext::Kind::INSTRUMENT: {
            const int id = s_.eq.caller.instrId;
            if (id >= 0 && id < static_cast<int>(p.instruments.size())) {
                p.instruments[static_cast<size_t>(id)].eqSlot = new_slot;
                host_.set_instrument_eq_slot(id, new_slot);
            }
            break;
        }
        case EqCallerContext::Kind::SAMPLE_EDITOR_FX:
            // The editor's session, not the document; its EQ is read on APPLY.
            s_.sampleEditor.fxEqSlot = new_slot;
            return;
    }

    // Dirty and armed, without mark_modified's heavy push.
    mark_dirty_and_arm_autosave();
}

void InputDispatcher::push_eq_band_to_engine() {
    const Project& p       = *s_.project;
    const int      slot    = s_.eq.slotIndex;
    const int      bandIdx = s_.eq.cursor_band();

    if (slot < 0 || slot >= static_cast<int>(p.eqPresets.size())) return;
    const songcore::EqPreset& preset = p.eqPresets[static_cast<size_t>(slot)];
    if (bandIdx < 0 || bandIdx >= static_cast<int>(preset.bands.size())) return;
    const songcore::EqBand& band = preset.bands[static_cast<size_t>(bandIdx)];

    host_.set_eq_band(slot, bandIdx, band.type, band.freq, band.gain, band.q);

    // ⚠️ Then re-hand the slot: set_eq_band writes the bank, and only a re-assign recompiles the
    // consumer. Through apply_caller_eq_slot_change, so an unassigned EQ adopts the slot in the project
    // too (else it is heard while the cell reads "--").
    apply_caller_eq_slot_change(slot);
}

}  // namespace pt::ui
