# Actual browser setup portal acceptance

```bash
node tests/portal_real/run.mjs /tmp/portal-acceptance
MATEJA_PORTAL_SEEDS=16 node tests/portal_real/run.mjs /tmp/portal-expanded
```

Requires local Node.js and Chromium (set CHROMIUM for another installed binary).
No new packages are downloaded. The script starts Chromium with a temporary
profile and a DevTools pipe, describes no real clock/credentials, intercepts every
page request and serves exact firmware HTML/JS from SetupPortal.cpp and
PortalPage.h. All endpoint results, Wi-Fi names, dates, messages and repository
names are synthetic. The host resolver makes external hosts unavailable; the
test records any request outside the fixture origin as an error. It closes the
browser and removes the temporary profile. No physical device or existing
browser session is used.

The browser runs actual CSS/DOM and mouse events, checks geometry at
320/360/390/430/1280 CSS pixels, opens the local portal sections, exercises
Wi-Fi add/edit/cancel and polling, album paging and selection, auth-control
visibility, ordinary date/OTA confirmation, status refresh, close and
cancel. It also checks failed/corrupted/slow responses, a real 10-second
browser fetch abort, read-only reconciliation (no POST replay), and disabled
controls during requests. A deterministic seed generates normal UI sequences.
The screenshots are actual Chromium viewport images. The fixture models
only displayed/API values; it does not prove a real AP, SD write, NTFY, Immich,
GitHub, OTA or alarm outcome.

Initial five-width, eight-seed campaign: 446 checks, 305 real mouse events,
61 screenshots, 7 failures (hidden album selector at each width, failed
Wi-Fi request unable to recover by manual refresh, slow service request left
controls visually enabled). Corrected same campaign passed 446/446.
Final ordinary neutral-fixture 16-seed campaign: 730 checks, 539 real mouse
events, 70 screenshots, zero failures, blocked clicks or external requests.
