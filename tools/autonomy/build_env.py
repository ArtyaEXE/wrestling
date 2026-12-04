"""Release build and paired acceptance traces used by the autonomy audit (Windows/MSVC)."""
import os
from pathlib import Path
import shutil
import subprocess

ROOT = Path(__file__).resolve().parents[2]


def run(args, **kwargs):
    return subprocess.run(list(map(str, args)), check=True, **kwargs)


def environment():
    env = os.environ.copy()
    if not shutil.which('cl'):
        finder = Path(os.environ['ProgramFiles(x86)']) / 'Microsoft Visual Studio/Installer/vswhere.exe'
        vs = run([finder, '-latest', '-products', '*', '-requires',
                  'Microsoft.VisualStudio.Component.VC.Tools.x86.x64', '-property', 'installationPath'],
                 capture_output=True, text=True).stdout.strip()
        output = subprocess.check_output(f'call "{vs}\\VC\\Auxiliary\\Build\\vcvars64.bat" >nul && set',
                                         shell=True, text=True, errors='replace')
        env.update({k.upper(): v for k, v in (line.split('=', 1) for line in output.splitlines()
                                             if '=' in line and not line.startswith('='))})
    vs = Path(env['VSINSTALLDIR'])
    tool_dir = vs / 'Common7/IDE/CommonExtensions/Microsoft/CMake'
    env['PATH'] = os.pathsep.join([str(tool_dir / 'CMake/bin'), str(tool_dir / 'Ninja'), env['PATH']])
    return env


def build(folder, evidence, env):
    cmake = shutil.which('cmake', path=env['PATH'])
    run([cmake, '-S', ROOT/'engine', '-B', folder, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Release',
         '-DCMAKE_C_COMPILER=cl', '-DCMAKE_CXX_COMPILER=cl', '-DCMAKE_EXPORT_COMPILE_COMMANDS=ON',
         '-DWWF_HEADLESS_TESTS=ON', f'-DSDL2_DIR={ROOT}/third_party/SDL2-2.30.9/cmake'], env=env)
    targets = ['check_player_linkage']
    if evidence is not None:
        targets.extend(('check_roster_no_modules', 'check_match_outcomes_no_modules', 'check_championship_no_modules'))
        env = {**env, 'WWF_AUTONOMY_EVIDENCE': str(evidence)}
    run([cmake, '--build', folder, '--parallel', '8', '--target', *targets], env=env)
