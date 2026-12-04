#!/usr/bin/env python3
"""Fail fast on missing offline build prerequisites without fetching anything."""
from pathlib import Path
import subprocess
import sys
ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from dependencies import JUCE_REVISION
juce = ROOT / 'build/deps/JUCE'
image = ROOT / 'build/offline/opensampl-builder-arm64.tar'
errors = []
if not (juce / 'modules/juce_core/juce_core.h').is_file():
    errors.append('JUCE headers missing: run ./prepare-dependencies.sh while online')
else:
    try:
        actual = subprocess.check_output(['git','-C',str(juce),'rev-parse','HEAD'], text=True, stderr=subprocess.DEVNULL).strip()
        if actual != JUCE_REVISION:
            errors.append(f'JUCE revision mismatch: {actual} != {JUCE_REVISION}')
    except (OSError, subprocess.CalledProcessError):
        errors.append('JUCE git metadata unavailable: cannot verify pinned revision')
if not image.is_file():
    errors.append('Offline ARM64 builder image missing: run ./prepare-dependencies.sh while online')
if errors:
    print('Offline prerequisites INCOMPLETE:')
    for error in errors: print(' -',error)
    sys.exit(1)
print('Offline prerequisite files present and JUCE revision verified.')
