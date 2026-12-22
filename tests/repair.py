# SPDX-FileCopyrightText: 2026 NanoTank
# SPDX-License-Identifier: GPL-3.0-or-later

"""Local V1 checks with independently labeled frame slots and copied audio packets."""

from fractions import Fraction
import hashlib
import json
from pathlib import Path
import random
import shutil
import subprocess
import sys
import tempfile


CLI, FFMPEG, FFPROBE = sys.argv[1:]
WIDTH, HEIGHT, COUNT = 96, 64, 480


def process(*args, raw=None, code=0, error=None):
    run = subprocess.run([str(a) for a in args], input=raw, capture_output=True)
    expected = code if isinstance(code, tuple) else (code,)
    if run.returncode not in expected or (error and error not in run.stderr.decode(errors="replace")):
        raise AssertionError(f"Exit {run.returncode}, expected {code}: {run.stderr.decode(errors='replace')}")
    return run.stdout


def ffmpeg(*args, raw=None):
    return process(FFMPEG, "-hide_banner", "-loglevel", "error", "-nostdin", "-n",
                   "-filter_threads", "1", *args, raw=raw)


def slot(index):
    return index - (index + 3) // 6


def pixels(label):
    rng = random.Random(label ^ 0x5EED)
    values = bytes(rng.randrange(32, 215) for _ in range(128))
    raster = b"".join(bytes(value for sample in values[row:row+16] for value in [sample] * 6) * 8
                      for row in range(0, 128, 16))
    return raster


def movie(path, *, edit=False, shift=0, unrelated=False, static=False, delayed=True, changed_timing=False,
          audio="aac", compression=0, compensated=False, conflict=False):
    chroma = bytes([112]) * (WIDTH * HEIGHT // 4) + bytes([147]) * (WIDTH * HEIGHT // 4)
    content = []
    gamma = bytes(min(255, round(255 * (x / 255) ** 0.84 * 0.88 + 6)) for x in range(256))
    for index in range(COUNT):
        move = shift + (1 if compensated and 140 <= index < 280 else 0)
        label = 5 if static else slot(index + move) + (100_000 if unrelated else 0)
        raster = pixels(label)
        if edit:
            raster = bytearray(raster.translate(gamma))
            if 173 <= index < 260:
                raster[:] = bytes([175]) * len(raster)
            else:
                x = (index % 12) * 3
                for y in range(8):
                    raster[y*WIDTH+x:y*WIDTH+x+24] = bytes([232]) * 24
                for y, line in enumerate(("#####", "..#..", "..#..", "..#..", "..#..")):
                    for col, mark in enumerate(line):
                        if mark == "#":
                            raster[(y+9)*WIDTH+x+col] = 240
            raster = bytes(raster)
        changed_chroma = (bytes([168]) * (WIDTH * HEIGHT // 4) + chroma[WIDTH * HEIGHT // 4:]
                          if conflict and index == 33 else chroma)
        content.extend((raster, changed_chroma))
    filters = "setpts=PTS+3" if delayed else "setpts=PTS"
    if changed_timing:
        filters += "+if(gte(N\\,160)\\,2\\,0)"
    args = ["-copyts", "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", f"{WIDTH}x{HEIGHT}", "-r", "30",
            "-i", "-", "-f", "lavfi", "-i", f"sine=frequency={680 if edit else 377}:sample_rate=48000:duration=16.09",
            "-itsoffset", "0.025", "-f", "lavfi", "-i", f"sine=frequency={920 if edit else 633}:sample_rate=48000:duration=16.04",
            "-map", "0:v:0", "-map", "1:a:0", "-map", "2:a:0", "-vf", filters, "-fps_mode", "passthrough",
            "-threads:v", "1", "-c:a", audio]
    if path.suffix == ".mp4":
        args += ["-c:v", "libx264", "-preset", "ultrafast", "-crf", str(compression), "-use_editlist", "1",
                 "-movie_timescale", "90000"]
    else:
        args += ["-c:v", "ffv1"]
    ffmpeg(*args, "-avoid_negative_ts", "disabled", path, raw=b"".join(content))


def hashes(path):
    framehash = ffmpeg("-i", path, "-map", "0:v", "-threads:v", "1", "-fps_mode", "passthrough",
                       "-f", "framehash", "-").decode()
    return [line.rsplit(",", 1)[-1].strip() for line in framehash.splitlines() if not line.startswith("#")]


def probe(path, streams):
    return json.loads(process(FFPROBE, "-v", "error", "-select_streams", streams,
                              "-show_packets", "-show_streams", "-show_data_hash", "sha256", "-of", "json", path))


def timestamps(before, after):
    inputs, outputs = probe(before, "a"), probe(after, "a")
    assert len(inputs["streams"]) == len(outputs["streams"]) == 2
    for a, b in zip(inputs["streams"], outputs["streams"]):
        keys = ("codec_name", "sample_rate", "channel_layout", "channels", "extradata_hash")
        assert all(a.get(key) == b.get(key) for key in keys)
        ap = [p for p in inputs["packets"] if p["stream_index"] == a["index"]]
        bp = [p for p in outputs["packets"] if p["stream_index"] == b["index"]]
        assert len(ap) == len(bp)
        tb1, tb2 = Fraction(a["time_base"]), Fraction(b["time_base"])
        for x, y in zip(ap, bp):
            assert x["data_hash"] == y["data_hash"] and x.get("side_data_list") == y.get("side_data_list")
            assert all(abs(int(x[k])*tb1 - int(y[k])*tb2) <= tb1 + tb2 for k in ("pts", "dts", "duration"))
    a, b = probe(before, "v")["streams"][0], probe(after, "v")["streams"][0]
    assert int(a["start_pts"]) * Fraction(a["time_base"]) == int(b["start_pts"]) * Fraction(b["time_base"])
    assert Fraction(b["avg_frame_rate"]) == 25


def args(source, report, destination, *extra):
    return [CLI, "repair", source, "--analysis-file", report, "--destination", destination, *extra]


def prepare(call, binding):
    result = json.loads(process(*call, "--output", "json", "--binding-file", binding))
    return result, hashlib.sha256(binding.read_bytes()).hexdigest()


def execute(call, binding, approval, *, code=(0, 3), error=None, action="execute"):
    return process(*call, "--action", action, "--binding-file", binding, "--approval", approval,
                   code=code, error=error)


def analyze(source, output, signatures=False):
    report = process(CLI, "analyze", source, "--output", "json", "--signatures", "yes" if signatures else "no")
    output.write_bytes(report)
    parsed = json.loads(report)
    assert parsed["cadence"]["supported"], parsed["cadence"]
    assert parsed["plan"]["keep_indices"] == [i for i in range(COUNT) if i % 6 != 3], parsed["plan"]["reasons"]
    return parsed


def main():
    with tempfile.TemporaryDirectory(prefix="cliprepair-v1-") as work:
        d=Path(work)
        source=d/"source '$(exit 77)'.mp4"
        movie(source)
        report=d/"analysis.json"
        saved=analyze(source, report, True)
        keep=saved["plan"]["keep_indices"]
        assert saved["plan"]["verified_cfr"] and not saved["plan"]["zero_origin"]
        output=d/"exact '$(exit 77)'.mp4"
        renamed=d/"byte-identical.mp4"
        shutil.copyfile(source, renamed)
        exact=args(renamed,report,output,"--encoder","h264")
        binding=d/"exact.json"
        data, approval=prepare(exact,binding)
        process(*exact, "--threads", "0", code=2, error="--threads requires auto")
        assert data["correspondence"] == "exact" and data["output_start"] > 0
        execute(exact, binding, "0"*64, code=1, error="approval SHA-256 mismatch")
        execute(exact+["--quality","1"], binding, approval, code=1, error="changed after approval")
        original_report = report.read_bytes()
        report.write_bytes(original_report+b"\n")
        execute(exact,binding,approval,code=1,error="changed after approval")
        report.write_bytes(original_report)
        output.symlink_to(source)
        execute(exact,binding,approval,code=1,error="already exists")
        output.unlink()
        # A CPU budget change between approval and execution leaves the recipe binding intact.
        result=json.loads(execute(exact+["--threads","1"],binding,approval,error="Encoding completed"))
        assert result["exact_frame_mapping"] and result["audio_streams"] == 2
        assert result["audio_trim_packets_verified"] >= 1 and result["video_first_pts"] > 0
        original=hashes(source)
        assert hashes(output)==[original[i] for i in keep]
        timestamps(source,output)
        assert json.loads(execute(exact+["--threads","auto"],binding,approval,action="validate",
                                  error="Validation / output decode and evidence completed"))["exact_frame_mapping"]
        execute(exact,binding,approval,code=1,error="already exists")
        correct_output=output.read_bytes()
        truncated=d/"shortened.mp4"
        ffmpeg("-i",output,"-map","0","-c","copy","-frames:v",str(len(keep)-1),truncated)
        output.write_bytes(truncated.read_bytes())
        execute(exact,binding,approval,code=1,action="validate")
        output.write_bytes(correct_output)
        # A same-length byte change after preparation must be rejected.
        before=renamed.read_bytes()
        renamed.write_bytes(before[:-1]+bytes([before[-1]^1]))
        call=args(renamed,report,d/"changed.mp4","--encoder","h264")
        process(*call,code=1,error="SHA-256")

        modified=d/"modified.json"
        changed=json.loads(report.read_bytes())
        changed["plan"]["keep_indices"][1]=0
        modified.write_text(json.dumps(changed))
        process(*args(source,modified,d/"bad.mp4","--encoder","h264"),code=1,error="disagrees")
        del changed["source"]["sha256"]
        modified.write_text(json.dumps(changed))
        process(*args(source,modified,d/"bad.mp4","--encoder","h264"),code=1,error="saved analysis field")
        process(*args(source,report,d/"bad.mkv"),code=1,error="AAC")
        lossy=args(source,report,d/"lossy.mp4","--encoder","h264","--quality","12")
        lossy_binding=d/"lossy-binding.json"
        _,lossy_token=prepare(lossy,lossy_binding)
        metrics=json.loads(execute(lossy,lossy_binding,lossy_token,code=3))
        assert not metrics["exact_frame_mapping"] and metrics["index_aligned_reduced_luma_ssim"]["mean"]>0

        edited=d/"edited.mp4"
        movie(edited, edit=True, compression=19)
        transfer=["--encoder","h264","--source-policy","transfer"]
        derivative=d/"edited-repair.mp4"
        assisted=args(edited,report,derivative,*transfer)
        assisted_binding=d/"assisted.json"
        info,token=prepare(assisted,assisted_binding)
        assert info["correspondence"]=="supported" and info["unverified_frames"]>=70, info
        altered=edited.read_bytes()
        edited.write_bytes(altered[:-1]+bytes([altered[-1]^1]))
        execute(assisted,assisted_binding,token,code=1)
        edited.write_bytes(altered)
        assert json.loads(execute(assisted,assisted_binding,token,code=3))["exact_frame_mapping"]
        target_hashes=hashes(edited)
        assert hashes(derivative)==[target_hashes[i] for i in keep]
        timestamps(edited,derivative)

        absent=d/"no-signatures.json"
        saved.pop("correspondence")
        absent.write_text(json.dumps(saved))
        fallback=args(edited,absent,d/"derived-evidence.mp4",*transfer,"--original",source)
        info,_=prepare(fallback,d/"derived-evidence.json")
        assert info["correspondence"]=="supported"
        replacement=d/"replacement.mp4"
        movie(replacement,unrelated=True)
        check_with_evidence=args(replacement,report,d/"unrelated-check.mp4",*transfer)
        info,_=prepare(check_with_evidence,d/"unrelated-check.json")
        assert info["correspondence"]=="inconclusive"
        manual_call=args(replacement,absent,d/"replacement-repair.mp4",*transfer)
        no_evidence=d/"inconclusive.json"
        info,token=prepare(manual_call,no_evidence)
        assert info["correspondence"]=="inconclusive"
        execute(manual_call,no_evidence,token,code=1,error="inconclusive")
        timeline=manual_call+["--transfer-check","timeline"]
        no_declaration=d/"undeclared.json"
        info,token=prepare(timeline,no_declaration)
        execute(timeline,no_declaration,token,code=1,error="inconclusive")
        timeline+=["--declare-frame-alignment","yes"]
        timeline_binding=d/"timeline.json"
        info,token=prepare(timeline,timeline_binding)
        assert info["correspondence"]=="operator-declared" and info["unverified_frames"]==COUNT
        assert json.loads(execute(timeline,timeline_binding,token,code=3))["exact_frame_mapping"]

        for name, options in (("shifted", {"shift":1}), ("compensated", {"compensated":True}),
                              ("static", {"static":True}), ("timing", {"changed_timing":True})):
            media=d/(name+".mp4")
            movie(media,**options)
            call=args(media,report,d/(name+"-output.mp4"),*transfer)
            if name=="timing":
                process(*call,code=1,error="CFR")
                process(*call,"--transfer-check","timeline","--declare-frame-alignment","yes",code=1,error="CFR")
            else:
                b = d/(name+"-binding.json")
                info,token=prepare(call,b)
                expected = ("conflict",) if name == "shifted" else ("conflict", "inconclusive")
                assert info["correspondence"] in expected, (name,info)
                execute(call,b,token,code=1)

        conflict_source=d/"conflict.mp4"
        movie(conflict_source,conflict=True)
        conflict_report=d/"conflict-analysis.json"
        raw=process(CLI,"analyze",conflict_source,"--output","json")
        conflict_report.write_bytes(raw)
        assert json.loads(raw)["plan"]["unresolved_conflicts"]==[33]
        process(*args(conflict_source,conflict_report,d/"conflict-output.mp4","--encoder","h264",
                      "--review-note","operator review"),code=1,error="unresolved frame conflicts")

        pcm=d/"pcm.mkv"
        movie(pcm,audio="pcm_s16le",delayed=False)
        pcm_report=d/"pcm-analysis.json"
        analyze(pcm,pcm_report)
        pcm_out=d/"pcm-repaired.mkv"
        call=args(pcm,pcm_report,pcm_out)
        b=d/"pcm-binding.json"
        _,token=prepare(call,b)
        assert json.loads(execute(call,b,token))["audio_streams"]==2
        pcm_hashes=hashes(pcm)
        assert hashes(pcm_out)==[pcm_hashes[i] for i in keep]


if __name__ == "__main__":
    main()
