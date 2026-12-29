"""Keep the embedded offline page and its DOM contract intact."""
from html.parser import HTMLParser
from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[1]


class Page(HTMLParser):
    def __init__(self):
        super().__init__()
        self.ids = []
        self.forms = []
        self.scripts = []
        self.details = 0

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        if "id" in attrs:
            self.ids.append(attrs["id"])
        if tag == "form":
            self.forms.append(attrs)
        if tag == "script":
            self.scripts.append(attrs.get("src"))
        if tag == "details":
            self.details += 1
        for key in ("src", "href"):
            if key in attrs:
                assert attrs[key].startswith(("/", "#"))
                assert not attrs[key].startswith("//")


def test_offline_portal_dom():
    source = (ROOT / "src/SetupPortal.cpp").read_text()
    script = (ROOT / "include/PortalPage.h").read_text()
    # The actual HTML is split around the firmware version and photo count.
    head = source.split('constexpr char page[] = R"HTML(', 1)[1].split(')HTML"', 1)[0]
    tail = source.split('constexpr char footer[] = R"HTML(', 1)[1].split(')HTML"', 1)[0]
    html = head + "1.1.1</b></div><div><span>Fotografije na uri</span><b>80" + tail
    page = Page()
    page.feed(html)
    assert len(page.ids) == len(set(page.ids))
    assert set(re.findall(r"el\('([^']+)'\)", script)) <= set(page.ids)
    assert page.details == 7
    assert page.scripts == ["/app.js"]
    assert any(f.get("action") == "/close" and f.get("method") == "post"
               for f in page.forms)
    assert "[hidden]{display:none!important}" in html
    assert "innerHTML" not in script
    assert len(html.encode()) < 22000
    assert len(script.encode()) < 18000
