import test from 'node:test';
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = fileURLToPath(new URL('../', import.meta.url));
const compiler = spawnSync('g++', ['--version'], { encoding: 'utf8' });

test('native CLI matches scalar output and emits machine-readable CSV', {
  skip: compiler.error || compiler.status !== 0 ? 'g++ is not installed' : false,
}, (t) => {
  const temp = fs.mkdtempSync(path.join(os.tmpdir(), 'vectorlab-native-'));
  t.after(() => fs.rmSync(temp, { recursive: true, force: true }));
  const executable = path.join(temp, 'vectorlab-native');
  const source = path.join(root, 'native', 'benchmark.cpp');
  const build = spawnSync('g++', [
    '-O3', '-std=c++17', '-fopenmp', source, '-o', executable,
  ], { encoding: 'utf8', timeout: 120000 });
  assert.equal(build.status, 0, build.stderr || build.stdout);

  const input = path.join(temp, 'fixture.ppm');
  const header = Buffer.from('P6\n# deterministic fixture\n3 2\n255\n');
  const rgb = Buffer.from([
    0, 0, 0, 255, 255, 255, 23, 81, 194,
    248, 7, 42, 17, 128, 233, 255, 125, 3,
  ]);
  fs.writeFileSync(input, Buffer.concat([header, rgb]));
  const output = path.join(temp, 'results.csv');
  const run = spawnSync(executable, [
    '--input', input, '--output', output, '--threads', '2', '--samples', '2',
  ], { encoding: 'utf8', timeout: 120000 });
  assert.equal(run.status, 0, run.stderr || run.stdout);

  const lines = fs.readFileSync(output, 'utf8').trim().split(/\r?\n/);
  assert.ok([5, 9].includes(lines.length));
  assert.match(lines[0], /measurement_order/);
  const rows = lines.slice(1).map((line) => line.split(','));
  assert.equal(new Set(rows.map((row) => row[1])).size, 2);
  for (const operation of ['"grayscale"', '"brightness"']) {
    const operationRows = rows.filter((row) => row[1] === operation);
    assert.ok(operationRows.some((row) => row[5] === '"OpenMP scalar"'));
    const hashes = operationRows.map((row) => row[11]);
    assert.equal(new Set(hashes).size, 1);
  }
});
