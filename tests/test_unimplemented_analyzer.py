import pathlib, subprocess, sys, tempfile
root = pathlib.Path(__file__).resolve().parents[1]
report = root / 'vice_city_analysis' / 're_report.txt'
with tempfile.TemporaryDirectory() as tmp:
    out = pathlib.Path(tmp) / 'analysis.md'
    subprocess.run([sys.executable, root / 'tools' / 'analyze_unimplemented.py', report, '-o', out], check=True)
    data = out.read_text()
    assert '- Unsupported report entries: **32**' in data
    assert '- Unique (PC, word, opcode) sites: **17**' in data
    assert '`0x0010FEA4`' in data and '`0x4A00D839`' in data
print('unsupported-instruction analyzer regression: PASS')
