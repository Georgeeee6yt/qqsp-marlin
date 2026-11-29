#!/usr/bin/env python3
"""Compile actual extracted SLA functions from original ZIP and .g tree with host stubs.
Usage: python run_host.py /path/to/original.zip
This is NOT a Marlin firmware build. No GPIO, ARM asm, interrupts or planner producer.
"""
from pathlib import Path
import sys, zipfile, subprocess, tempfile, re, hashlib
here=Path(__file__).resolve().parent
root=here.parents[2]
orig=Path(sys.argv[1]).resolve()
with zipfile.ZipFile(orig) as z:
    src0=z.read(next(n for n in z.namelist() if n.endswith('/Marlin/src/module/stepper.cpp'))).decode()
src1=(root/'Marlin/src/module/stepper.cpp').read_text()
def extract(s, sig):
    a=s.index(sig); b=s.index('{',a); depth=1; i=b+1
    while depth:
        depth+=(s[i]=='{')-(s[i]=='}'); i+=1
    return s[a:i]
def build_src(s, patched):
    sigs=['void Stepper::smooth_lin_adv_reset(', 'void Stepper::set_la_interval(', 'uint32_t Stepper::sla_bezier(']
    if patched: sigs+=['bool Stepper::sla_rate_in_block(']
    sigs+=['bool Stepper::smooth_lin_adv_lookahead(', 'uint32_t Stepper::smooth_lin_adv_isr(']
    # Use Marlin portable Bezier fallback, not its ARM inline asm.
    coef=extract(s,'FORCE_INLINE void Stepper::_calc_bezier_curve_coeffs(').replace('FORCE_INLINE ','')
    b=s.index('uint32_t t = bezier_AV * curr_step;',s.index('For non ARM targets, we provide a fallback implementation.'))
    e=s.index('return (int32_t) acc;',b)+len('return (int32_t) acc;')
    ev='int32_t Stepper::_eval_bezier_curve(uint32_t curr_step) {\n'+s[b:e]+'\n}'
    return coef+'\n'+ev+'\n'+'\n'.join(extract(s,sig) for sig in sigs)
res=here/'results'; res.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory() as td:
    td=Path(td)
    for name,s,patched in [('original',src0,False),('g',src1,True)]:
        (td/'extracted.inc').write_text(build_src(s,patched))
        cmd=['g++','-std=c++17','-O2','-Wall','-Wextra','-fsanitize=undefined','-fno-sanitize-recover=undefined',f'-DG_BUILD={int(patched)}','-I'+str(td),str(here/'host.cpp'),'-o',str(td/name)]
        p=subprocess.run(cmd,capture_output=True,text=True); (res/f'{name}_host_build.log').write_text(' '.join(cmd)+'\n'+p.stdout+p.stderr+f'\nexit={p.returncode}\n'); p.check_returncode()
        for mode in ['normal','overflow']:
            p=subprocess.run([str(td/name),mode,str(td/f'{name}_vectors.bin')],capture_output=True,text=True)
            (res/f'{name}_{mode}.txt').write_text(p.stdout+p.stderr+f'exit={p.returncode}\n')
            print(name,mode,p.returncode,p.stdout,p.stderr,sep='\n')
            if mode=='normal' or patched: p.check_returncode()
            elif 'signed integer overflow' not in p.stderr: raise RuntimeError('Expected original overflow was not reproduced')
        p=subprocess.run(['size',str(td/name)],capture_output=True,text=True); (res/f'{name}_host_size.txt').write_text(p.stdout)

    a=(td/'original_vectors.bin').read_bytes(); b=(td/'g_vectors.bin').read_bytes()
    assert len(a)==len(b)==400000 and a==b
    (res/'vector_compare.txt').write_text('100000/100000 uint32 results match byte-for-byte (invalid sentinel UINT32_MAX).\nSHA256 '+hashlib.sha256(a).hexdigest()+'\n')
    logs=[(res/f'{n}_normal.txt').read_text() for n in ['original','g']]
    hashes=[re.findall(r'hash=([0-9a-f]+)', t) for t in logs]
    assert len(hashes[0])==len(hashes[1])==10 and hashes[0]==hashes[1]
    assert 'zero_rate_pending=5\n' in logs[0] and 'zero_rate_pending=4294967295\n' in logs[1]
    with (res/'vector_compare.txt').open('a') as f: f.write('All 8 constant-rate profile hashes and signed retract/prime rate hash match. Zero-rate pending cancellation regression passes.\n')
