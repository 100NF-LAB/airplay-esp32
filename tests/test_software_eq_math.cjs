const assert = require('node:assert/strict');
const eq = require('../data/www/software-eq.js');
const base = () => ({preset:'custom',mode:'advanced',bands:Array.from({length:15},(_,i)=>({enabled:i===0,type:'peak',frequency_hz:100,q:1,gain_db:0}))});
let config=base(),design=eq.design(config,44100);
assert(Math.abs(design.headroom_db)===0);
assert.equal(eq.response(design.coefficients,1000,44100),0);
config.bands[0]={enabled:true,type:'peak',frequency_hz:1000,q:1,gain_db:6};
design=eq.design(config,48000);
assert(Math.abs(eq.response(design.coefficients,1000,48000)-6)<.005);
assert(Math.abs(design.headroom_db+6)<.005);
for(const rate of [44100,48000])for(const type of ['peak','low_shelf','high_shelf','high_pass','low_pass'])for(const frequency_hz of [20,100,1000,19000,20000]) {
  config.bands[0]={enabled:true,type,frequency_hz,q:10,gain_db:type.endsWith('pass')?0:12};
  design=eq.design(config,rate);
  assert(design.coefficients.flat().every(Number.isFinite));
  for(let i=0;i<=2000;i++)assert(eq.response(design.coefficients,rate*.5*i/2000,rate)+design.headroom_db<.03);
}
config=base();config.bands[0].gain_db=.1;assert(!eq.valid(config));
config.bands[0].gain_db=.5;assert(eq.valid(config));
config.bands[0].type='high_pass';assert(!eq.valid(config));
config.bands[0].gain_db=0;assert(eq.valid(config));
config.bands.push(config.bands[0]);assert(!eq.valid(config));
console.log('Software EQ browser math passed: true coefficients, headroom, HP/LP and parameter bounds.');
