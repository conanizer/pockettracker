"""Chromium end-to-end check using virtual Web MIDI ports, without hardware."""
from playwright.sync_api import sync_playwright


def check(page):
    logs, errors = [], []
    page.on("console", lambda msg: logs.append(msg.text))
    page.on("pageerror", lambda error: errors.append(str(error)))
    page.add_init_script("""
        window.sent = [];
        function port(name) {
            return {name, state:'connected', async open(){}, async close(){},
                    send(bytes){sent.push(Array.from(bytes))}};
        }
        window.keys = port('Test keys');
        window.synth = port('Test synth');
        window.access = {inputs:new Map([[1,keys]]), outputs:new Map([[2,synth]])};
        navigator.requestMIDIAccess = async options => {
            if (options.sysex) throw new Error('Unexpected SysEx');
            return access;
        };
    """)
    page.goto("http://127.0.0.1:8080/?fullscreen")
    page.wait_for_selector("#start:enabled")
    page.evaluate("""Module.FS.writeFile('/PocketTracker/settings.json',
        JSON.stringify({topPanelAsked:true,midi_sync_out:true}))""")
    page.click("#midi")
    page.click("#start")
    page.wait_for_function("document.fullscreenElement && keys.onmidimessage != null")
    width, height = page.evaluate("[Module.canvas.clientWidth,Module.canvas.clientHeight]")
    assert abs(width * 3 - height * 4) <= 4
    page.evaluate("""() => {
      keys.onmidimessage({data:Uint8Array.of(144,60,100)});
      keys.onmidimessage({data:Uint8Array.of(128,60,0)});
    }""")
    page.keyboard.press("a")
    page.keyboard.press("Space")
    page.wait_for_function("sent.some(m => m[0] === 248)", timeout=5000)
    page.dblclick("canvas")
    page.wait_for_function("!document.fullscreenElement")
    page.evaluate("synth.state='disconnected'; access.onstatechange({port:synth})")
    page.wait_for_function("document.querySelector('#midiStatus').textContent.includes('Out: 0')")
    page.evaluate("synth.state='connected'; access.onstatechange({port:synth})")
    page.wait_for_function("document.querySelector('#midiStatus').textContent.includes('Test synth')")
    page.click("#midi")
    assert page.evaluate("keys.onmidimessage === null && sent.some(m=>m[1]===123)")
    page.keyboard.press("F10")
    page.wait_for_timeout(400)
    assert any("6 bytes at the port" in line and "6 drained" in line for line in logs), logs[-12:]
    assert not errors, errors


if __name__ == "__main__":
    with sync_playwright() as playwright:
        browser = playwright.chromium.launch(args=["--enable-unsafe-swiftshader"])
        check(browser.new_page())
        browser.close()
