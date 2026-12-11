from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]

class ForceHapticsTest(unittest.TestCase):
    def test_mapping_and_fail_closed(self):
        code = r'''
#include "teleop/force_haptics.hpp"
#include <cassert>
#include <limits>
using smrcore::peripherals::detail::ForceHaptics;
int main() {
    using smrcore::peripherals::detail::PhysicalHandAmplitudes;
    assert((PhysicalHandAmplitudes(.2, .6, false) == std::array<double, 2>{.2, .6}));
    assert((PhysicalHandAmplitudes(.2, .6, true) == std::array<double, 2>{.6, .2}));
    ForceHaptics h;
    std::array<double,6> f{};
    f[0]=5.0;
    for(int i=0;i<1000;++i) { assert(h.Update(f,.001,true)==0); }
    f[0]=20;
    double last=0;
    for(int i=0;i<2000;++i) {
        double a=h.Update(f,.001,true);
        assert(a>=last && a<=.7 && a-last<=.00200001); last=a;
    }
    assert(last>.699);
    assert(h.Update(f,.001,false)==0);
    f[0]=12.5;
    for(int i=0;i<2000;++i) { last=h.Update(f,.001,true); }
    assert(std::abs(last-.35)<1e-6);
    assert(h.Update(f,.5,true)==0);
    f[0]=std::numeric_limits<double>::quiet_NaN();
    assert(h.Update(f,.001,true)==0);
    f[0]=std::numeric_limits<double>::infinity();
    assert(h.Update(f,.001,true)==0);
    f={0,0,0,100,100,100};
    for(int i=0;i<1000;++i) { assert(h.Update(f,.001,true)==0); }
}
'''
        with tempfile.TemporaryDirectory() as tmp:
            source=Path(tmp)/'test.cpp';source.write_text(code)
            executable=Path(tmp)/'test'
            subprocess.run(['g++','-std=c++17','-I',str(ROOT),str(source),'-o',str(executable)],check=True)
            subprocess.run([str(executable)],check=True)

    def test_browser_expiry_and_grip(self):
        source=(ROOT/'src/protocols/pico/webxr_server.cpp').read_text()
        logic=source[source.index('let hapticAmplitude ='):source.index('function connect() {')]
        code = """const assert=require('assert');
let pulses=[];
let pad={buttons:[{}, {value:1}], hapticActuators:[{pulse:(a,d)=>{pulses.push([a,d]); return true;}}]};
let session={visibilityState:'visible', inputSources:[{handedness:'right',gamepad:pad}]};
let document={querySelector:()=>({textContent:''})};
""" + logic + """
hapticAmplitude=.5; hapticTime=100;
updateHaptics(150); assert.deepEqual(pulses.pop(),[.5,60]);
updateHaptics(400); assert.deepEqual(pulses.pop(),[0,60]);
hapticTime=450;pad.buttons[1].value=0;
updateHaptics(500); assert.deepEqual(pulses.pop(),[0,60]);
pad.buttons[1].value=1; session.visibilityState='hidden'; hapticTime=550;
updateHaptics(600); assert.deepEqual(pulses.pop(),[0,60]);
"""
        subprocess.run(['node','-e',code],check=True)

if __name__ == '__main__':
    unittest.main()
