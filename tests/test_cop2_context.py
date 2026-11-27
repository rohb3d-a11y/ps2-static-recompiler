import pathlib, subprocess, sys, tempfile
root=pathlib.Path(__file__).resolve().parents[1]
elf=pathlib.Path('/mnt/data/SLUS_205.52')
report=root/'vice_city_analysis'/'re_report.txt'
if elf.is_file():
    with tempfile.TemporaryDirectory() as td:
        out=pathlib.Path(td)/'context.md'
        subprocess.run([sys.executable,root/'tools'/'analyze_cop2_context.py',elf,report,'-o',out],check=True)
        data=out.read_text()
        assert 'COP2 surrounding-instruction analysis' in data
        assert '0x0010FEA4' in data
        assert 'unsupported site' in data
        assert 'COP2-macro' in data
print('COP2 context analyzer regression: PASS')
