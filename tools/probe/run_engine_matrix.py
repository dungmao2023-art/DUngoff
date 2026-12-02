"""Isolated Windows engine comparison; no product changes and no release.
Run after building dung-repaintprobe with the measurement patch.
"""
import argparse
import json
import os
from pathlib import Path
import subprocess
import time

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--probe", type=Path, required=True)
    parser.add_argument("--v2-program", type=Path, required=True)
    parser.add_argument("--coda-program", type=Path)
    parser.add_argument("--fixtures", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--timeout", type=int, default=120)
    args = parser.parse_args()
    if not 10 <= args.timeout <= 300:
        parser.error("timeout must be 10–300 seconds")
    probe = args.probe.resolve(strict=True)
    fixtures = args.fixtures.resolve(strict=True)
    cases = [("writer", "mau-van-ban.docx"), ("calc", "mau-doanh-thu.xlsx"),
             ("impress", "mau-trinh-chieu.pptx")]
    for _, file in cases:
        if not (fixtures / file).is_file():
            parser.error("missing fixture: " + file)
    output = args.output.resolve()
    output.mkdir(parents=True, exist_ok=False)
    configs = [("A", args.v2_program, False), ("B", args.v2_program, True)]
    if args.coda_program:
        configs += [("C", args.coda_program, False), ("D", args.coda_program, True)]
    records = []
    for label, program, unipoll in configs:
        program = program.resolve(strict=True)
        env = os.environ.copy()
        for key in ("DUNG_ENGINE_MODE", "DUNG_ENGINE_RUNLOOP", "SAL_LOK_OPTIONS",
                    "DUNG_LOK_UNIPOLL", "SAL_USE_VCLPLUGIN"):
            env.pop(key, None)
        if unipoll:
            env.update(DUNG_ENGINE_MODE="unipoll", DUNG_ENGINE_RUNLOOP="1")
        for mode, filename in cases:
            name = label + "-" + mode
            started = time.monotonic()
            record = {"configuration": label, "mode": mode, "program": str(program),
                      "unipoll": unipoll, "log": name + ".log"}
            with (output / record["log"]).open("wb") as log:
                try:
                    result = subprocess.run(
                        [str(probe), str(program), str(output / name),
                         str(fixtures / filename), mode],
                        env=env, stdout=log, stderr=subprocess.STDOUT,
                        timeout=args.timeout, check=False)
                    record.update(exit_code=result.returncode, timed_out=False)
                except subprocess.TimeoutExpired:
                    record.update(exit_code=None, timed_out=True)
                except OSError as error:
                    record.update(exit_code=None, timed_out=False, launch_error=str(error))
            record["duration_s"] = round(time.monotonic() - started, 3)
            lines = (output / record["log"]).read_text(encoding="utf-8", errors="replace").splitlines()
            record["metrics"] = [line for line in lines if line.startswith("REPAINT_METRIC ")]
            records.append(record)
            (output / "matrix.json").write_text(json.dumps(records, indent=2), encoding="utf-8")
            print(name, record["exit_code"], "timeout" if record["timed_out"] else "",
                  *record["metrics"], sep="\n", flush=True)
    # This is a diagnostic matrix, not a certification gate.
    # Missing metrics, crashes and timeouts remain in matrix.json.
    return 0

if __name__ == "__main__":
    raise SystemExit(main())
