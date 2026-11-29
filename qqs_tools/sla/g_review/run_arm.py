#!/usr/bin/env python3
"""Cortex-M3 *object-only* comparison of extracted SLA functions, using Clang.
No Arduino/STM32 HAL, no link, no flashable image. Uses actual ARM Bezier asm.
Usage: python run_arm.py /path/to/original.zip
"""
from pathlib import Path
import sys, subprocess, tempfile, zipfile
here=Path(__file__).resolve().parent
# Import extraction definitions only (host runner's execution is below the res assignment).
exec((here/'run_host.py').read_text().split('res=here/')[0])
head=(here/'host.cpp').read_text().split('#include "extracted.inc"')[0]
a=head.index('#include <cstdint>'); b=head.index('#define ENABLED',a)
head=head[:a]+'''#include <stdint.h>
template<class T> T mn(T a,T b){return a<b?a:b;}
template<class T> T mx(T a,T b){return a>b?a:b;}
template<class T> T cl(T a,T b,T c){return mn(mx(a,b),c);}
template<class T> T ab(T a){return a<0?-a:a;}
#define A(CODE) " " CODE "\\n\\t"
'''+head[b:]
head=head.replace('std::min','mn').replace('std::max','mx').replace('std::clamp','cl').replace('std::abs','ab')
a=head.index('struct MockPlanner'); b=head.index('struct Stepper',a)
head=head[:a]+'''struct MockPlanner {uint8_t movesplanned(); block_t* get_future_block(uint8_t);};
extern MockPlanner planner;
extern int32_t sla_raw_target,sla_k_q27,sla_alpha_q8,sla_refill_q8,sla_max_d,sla_vmax;
extern void sla_update_consts();
'''+head[b:]
res=here/'results'; res.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory() as d:
 d=Path(d)
 for name,s,patched in [('original',src0,False),('g',src1,True)]:
  code=build_src(s,patched)
  portable=extract(code,'int32_t Stepper::_eval_bezier_curve(')
  # There are multiple architecture-specific versions; select the one with the Cortex-M3 inline asm.
  offset=s.index('// For all the other 32bit CPUs'); arm=extract(s[offset:],'FORCE_INLINE int32_t Stepper::_eval_bezier_curve(').replace('FORCE_INLINE ','')
  code=code.replace(portable,arm)
  f=d/f'{name}.cpp'; f.write_text(head+'\n'+code)
  obj=d/f'{name}.o'
  cmd=['clang++','--target=arm-none-eabi','-mcpu=cortex-m3','-mthumb','-Os','-ffreestanding','-std=c++17','-fno-exceptions','-fno-rtti',f'-DG_BUILD={int(patched)}','-c',str(f),'-o',str(obj)]
  p=subprocess.run(cmd,capture_output=True,text=True)
  (res/f'{name}_arm_build.log').write_text(' '.join(cmd)+'\n'+p.stdout+p.stderr+f'\nexit={p.returncode}\n');p.check_returncode()
  for args,suffix in [(['size','-A',str(obj)],'size'),(['readelf','-sW',str(obj)],'symbols'),(['nm','-u',str(obj)],'undefined')]:
   p=subprocess.run(args,capture_output=True,text=True,check=True);(res/f'{name}_arm_{suffix}.txt').write_text(p.stdout)
  print(name, (res/f'{name}_arm_size.txt').read_text())
