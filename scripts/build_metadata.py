"""Embed a deterministic identifier for the actual bridge source, including dirty edits."""
from pathlib import Path
import sys

Import("env")
root = Path(env.subst("$PROJECT_DIR"))
sys.path.insert(0, str(root / 'scripts'))
from source_identity import source_identity
env.Append(CPPDEFINES=[("SCV2_SOURCE_ID", '\\"' + source_identity(root)[:16] + '\\"')])
