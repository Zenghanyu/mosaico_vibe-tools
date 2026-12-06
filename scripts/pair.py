"""Store the current device pairing key without putting it in shell history."""
from getpass import getpass
from pathlib import Path
from tempfile import NamedTemporaryFile
import os

folder = Path.home() / '.config' / 'omp-mosaico-reply'
key = getpass('Password shown on Mosaico (input hidden): ')
if not (8 <= len(key) <= 63 and all(33 <= ord(c) <= 126 for c in key)):
    raise SystemExit('Invalid password format; nothing changed.')
folder.mkdir(parents=True, mode=0o700, exist_ok=True)
with NamedTemporaryFile(mode='w', dir=folder, delete=False) as f:
    f.write(key + '\n')
os.replace(f.name, folder / 'pair-key')
print('Key stored for this user. Pair again after a board restart.')
