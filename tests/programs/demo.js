// Modern JavaScript, inside Chiral OS.
class Molecule { constructor(name, hand) { this.name = name; this.hand = hand; } mirror() { return new Molecule(this.name, this.hand === 'left' ? 'right' : 'left'); } toString() { return `${this.hand}-handed ${this.name}`; } }
const m = new Molecule('limonene', 'left');
print(`${m} -> ${m.mirror()}`);
const primes = [...Array(200).keys()].filter(n => n > 1 && ![...Array(n).keys()].some(d => d > 1 && n % d === 0));
print('primes:', primes.slice(-5).join(', '));
print(JSON.stringify({ map: Object.fromEntries(new Map([['a', 1n.toString()], ['b', 0.1 + 0.2]])), regex: 'chiral-os'.replace(/(\w+)-(\w+)/, '$2 $1') }));
function* fib() { let [a, b] = [0, 1]; for (;;) { yield a; [a, b] = [b, a + b]; } }
let out = []; for (const x of fib()) { if (x > 100) break; out.push(x); } print(out.join(' '));
let t = Date.now(), s = 0; for (let i = 0; i < 3e6; i++) s = (s + i * i) % 1000003; print('loop:', s);
let big = []; for (let i = 0; i < 3e5; i++) big.push({ i, t: 'x' + i }); print('objects:', big.reduce((a, o) => a + o.t.length, 0));
try { null.x } catch (e) { print('caught:', e.message); }
'done'
