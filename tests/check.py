"""Linux standalone tests only; no live realm, DB, or worldserver processes."""
from pathlib import Path
import os, signal, shlex, subprocess, tempfile, time
root=Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(dir='.') as directory:
    for name in ['engine','stress']:
        exe=Path(directory).resolve()/name
        cmd=shlex.split(os.getenv('CXX','g++'))+['-O2','-std=c++20','-Wall','-Wextra','-Werror','-x','c++',str(root/'tests'/(name+'.cpp.in')),'-o',str(exe)]
        subprocess.run(cmd,check=True)
        if name=='stress':
            for i in range(5):
                p=subprocess.Popen([exe]); time.sleep(0.05); p.kill()
                assert p.wait()==-signal.SIGKILL
            print('PASS: 5 forced standalone stress-process stops; fresh start follows',flush=True)
        subprocess.run([exe],check=True)
    subprocess.run(['python3',str(root/'tests/adapter.py')],check=True)
