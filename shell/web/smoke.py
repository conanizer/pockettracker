"""Playwright smoke test. Run serve.py first; the browser uses a fresh profile."""
from playwright.sync_api import sync_playwright


def check(page):
    errors = []
    page.on("pageerror", lambda error: errors.append(str(error)))
    page.goto("http://127.0.0.1:8080/")
    page.click("#start")
    page.wait_for_function("Module.SDL2?.audioContext?.state === 'running'")
    page.wait_for_function("Module.FS.analyzePath('/PocketTracker/Projects').exists")
    canvas = page.locator("#canvas")
    prompt = canvas.screenshot()
    page.keyboard.press("a")
    page.wait_for_function("Module.FS.analyzePath('/PocketTracker/settings.json').exists")
    page.wait_for_timeout(250)
    assert prompt != canvas.screenshot(), "first-run prompt did not close"

    data = b"file transfer test"
    page.set_input_files("#files", {"name": "test.wav", "mimeType": "audio/wav", "buffer": data})
    page.wait_for_selector("text=Imported into Samples")
    page.click("#download")
    with page.expect_download() as download:
        page.get_by_text("Samples/test.wav").click()
    assert download.value.path().read_bytes() == data
    page.reload()
    page.wait_for_selector("#start:enabled")
    assert page.evaluate("Module.FS.readFile('/PocketTracker/Samples/test.wav').length") == len(data)
    assert not errors, errors


if __name__ == "__main__":
    with sync_playwright() as playwright:
        browser = playwright.chromium.launch(args=["--enable-unsafe-swiftshader"])
        check(browser.new_page())
        browser.close()
