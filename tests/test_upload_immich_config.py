import pytest

from tools.upload_immich_config import build_config, read_credentials


def test_reads_existing_key_value_format(tmp_path):
    source = tmp_path / "immich_credentials.h"
    source.write_text(
        "IMMICH_URL=https://photos.example.com/\nIMMICH_KEY=secret-value\n",
        encoding="utf-8",
    )

    config = build_config(read_credentials(source))

    assert config == {
        "version": 1,
        "base_url": "https://photos.example.com",
        "api_key": "secret-value",
        "album": "Mateja CLK",
    }


@pytest.mark.parametrize(
    "contents, message",
    [
        ("IMMICH_URL=https://photos.example.com/\n", "IMMICH_KEY"),
        ("IMMICH_KEY=secret\n", "IMMICH_URL"),
        ("IMMICH_URL=http://photos.example.com\nIMMICH_KEY=secret\n", "HTTPS"),
        ("IMMICH_URL=https://photos.example.com/path\nIMMICH_KEY=secret\n", "HTTPS"),
        ("IMMICH_URL=https://photos.example.com\nIMMICH_KEY=a b\n", "whitespace"),
        ("IMMICH_URL=https://photos.example.com\nIMMICH_KEY=secret\nOTHER=x\n", "unknown"),
    ],
)
def test_rejects_invalid_credentials(tmp_path, contents, message):
    source = tmp_path / "immich_credentials.h"
    source.write_text(contents, encoding="utf-8")

    with pytest.raises(ValueError, match=message):
        build_config(read_credentials(source))
