import hashlib
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import battery_test  # noqa: E402


def test_default_is_the_four_modes():
    env, least, most = battery_test.test_env(battery_test.STEPS, 20)
    assert (least, most) == (24, 84)
    assert "KHR_BATTERY_STEPS=sharp,auto,sharp-saver,saver\n" in env
    assert "test.sav" in env and "recoded.sav" not in env


def test_steps_and_their_minutes():
    env, least, most = battery_test.test_env("auto,333/111/60,444/222/60/2x,333/55/30/12m,menu/6m", 8)
    assert (least, most) == (6 * 3 + 13 + 7, 9 * 3 + 13 + 7)
    assert "KHR_BATTERY_TEST=8\n" in env


@pytest.mark.parametrize("bad", ["", "fast", "333", "222/111", "333/99", "auto/45", "auto/0m", "auto,", "333/111/60/3x"])
def test_bad_steps(bad):
    with pytest.raises(ValueError):
        battery_test.test_env(bad, 8)


def test_the_normal_env_is_the_one_kept():
    assert hashlib.sha256(battery_test.NORMAL.encode()).hexdigest().startswith("9a8078f31a10df1a")


def test_the_fight_plays_from_its_own_save():
    env, _, _ = battery_test.test_env("sharp,saver", 12, "fight")
    assert "battery.sav" in env and "recoded.sav" not in env and "KHR_CHEAT=god\n" in env and "KHR_FAST_UNTIL=4600\n" in env
