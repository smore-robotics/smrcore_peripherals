import importlib.util
from pathlib import Path
import pytest

ROOT = Path(__file__).resolve().parents[1]
PINNED_SDK = (ROOT / '.sdk-version').read_text().strip()
spec = importlib.util.spec_from_file_location('notes', ROOT / 'scripts/release_notes.py')
notes = importlib.util.module_from_spec(spec)
spec.loader.exec_module(notes)


def test_release_identity_and_four_chains():
    text = notes.render('v0.0.3', 'example/peripherals', PINNED_SDK, 'a'*40)
    assert '<version>' not in text
    assert 'zhanhui-li-smore' not in text
    assert '0.0.3-cp310' in text
    assert f'Robot SDK: `{PINNED_SDK}`' in text
    for name in ['SpaceMouse', '六维力传感器', 'Pico', '主从臂', 'Master–follower']:
        assert name in text
    assert 'not include the Pico teleoperation binary' in text
    assert '每周' not in text


def test_sdk_documentation_must_match_pin():
    with pytest.raises(ValueError, match='pinned SDK'):
        notes.render('v0.0.3', 'example/peripherals', '9.9.9', 'a'*40)


@pytest.mark.parametrize('tag', ['v1.0', 'v01.0.0', 'main', 'v1.0.0;echo'])
def test_invalid_tags(tag):
    with pytest.raises(ValueError):
        notes.render(tag, 'example/peripherals', PINNED_SDK, 'a'*40)
