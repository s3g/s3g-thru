# Browser editor tests

Use Node.js 20 or later. From the repository root:

```sh
npm --prefix tests/browser ci
npm --prefix tests/browser exec -- playwright install chromium webkit
npm run test:browser
```

On Linux, add `--with-deps` to the Playwright install command if the browser
libraries are missing. Run `npm run test:browser -- --project=webkit` for WebKit
only. Use `--grep` after the same separator to run a specific scenario.

The tests load the real editor, its WebSocket protocol and its file downloads.
The fixture substitutes a Move for repeatable clip changes, rejected edits,
retries and delayed snapshots. No physical Move or network connection is needed
during the test. Tests use browser pointer and keyboard events on the actual
controls. The existing native and Composer tests cover the DSP-side handlers.

To test a module archive, extract it and point at the folder containing
`web_ui.html` and `assets`:

```sh
THRU_BROWSER_ROOT=/path/to/extracted/s3g-thru npm run test:browser
```

Failed runs retain screenshots and Playwright traces under
`build/browser-test`. Open a trace with
`npm --prefix tests/browser exec -- playwright show-trace /path/to/trace.zip`.
