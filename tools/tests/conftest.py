import shutil
import subprocess
import sys
from pathlib import Path

import pytest

FIXTURE = Path(__file__).parent / "fixtures" / "decomp"
REPO_ROOT = Path(__file__).resolve().parents[2]


def git(path, *args):
    subprocess.run(["git", "-C", str(path), "-c", "user.name=test", "-c", "user.email=test@invalid",
                    "-c", "commit.gpgsign=false", *args], check=True, capture_output=True)


@pytest.fixture
def decomp_tree(tmp_path):
    """A copy of the miniature decomp in its own git repository."""
    path = tmp_path / "decomp"
    shutil.copytree(FIXTURE, path)
    git(path, "init", "-q")
    git(path, "add", "-A")
    git(path, "commit", "-q", "-m", "fixture")
    return path


def run_cli(*args):
    return subprocess.run([sys.executable, "-m", "tools.gen", *map(str, args)],
                          cwd=REPO_ROOT, capture_output=True, text=True)
