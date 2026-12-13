# Phone settings — visual design

The portal uses a quiet, warm paper background, ink typography and a single
muted rose accent inspired by the physical clock. The serif wordmark is
rendered with a system font. All six existing sections remain native
disclosure panels, grouped by system, connection/content and maintenance.
The initial overview is collapsed so users see the available settings before
choosing one. No external fonts, frameworks, images or requests are required.
SVG line icons are embedded directly in the HTML and have no external sources.

Form IDs, endpoint names, session nonce, request bodies, close POST and
service/OTA code remain unchanged. Live data is rendered via textContent.
The connection status refers to the local setup page, not Internet access.
Buttons use consistent primary/secondary styling, explicit keyboard focus,
and 44px standard touch targets. Long SSIDs and device status values wrap.

The loopback socket test still exercises the complete embedded page and JS.
The DOM contract test checks unique IDs, all literal JS element references,
the six sections, local assets, and the original close form. A phone browser
visual check is still recommended at the next physical integration, including
small screens, long names, error messages, and native captive browsers.
