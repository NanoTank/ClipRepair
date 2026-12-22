# SPDX-FileCopyrightText: 2026 NanoTank
# SPDX-License-Identifier: GPL-3.0-or-later

"""Exercise real decoding and exports using independent synthetic slot labels."""

import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from fractions import Fraction


CLI, FFMPEG, FFPROBE, CXX, ROOT, A05 = sys.argv[1:]


def run(*args, expected=0, cwd=None):
    process = subprocess.run(args, cwd=cwd, capture_output=True, text=True)
    if process.returncode != expected:
        raise AssertionError(f"{Path(args[0]).name} exit {process.returncode}, expected {expected}\n{process.stderr}")
    return process.stdout


def failed(*args, contains):
    process = subprocess.run(args, capture_output=True, text=True)
    if not process.returncode or contains not in process.stderr:
        raise AssertionError(f"Expected failure containing {contains!r}\n{process.stderr}")


def ffmpeg(*args):
    return run(FFMPEG, "-hide_banner", "-v", "error", "-nostdin", "-n", "-filter_threads", "1", *args)


def frame_hashes(path):
    raw = ffmpeg("-i", path, "-map", "0:v:0", "-threads", "1", "-f", "framehash", "-")
    return [row.rsplit(",", 1)[-1].strip() for row in raw.splitlines() if row and not row.startswith("#")]


def audio_packets(path):
    raw = run(FFPROBE, "-v", "error", "-select_streams", "a", "-show_packets", "-show_streams",
              "-show_data_hash", "sha256", "-show_entries",
              "stream=index,time_base,sample_rate,channels,codec_name:packet=stream_index,pts,dts,duration,data_hash",
              "-of", "json", path)
    result = json.loads(raw)
    streams = []
    for stream in result["streams"]:
        timebase = Fraction(stream["time_base"])
        packets = [
            (packet["data_hash"], *(Fraction(packet[key]) * timebase for key in ("pts", "dts", "duration")))
            for packet in result.get("packets", ()) if packet["stream_index"] == stream["index"]
        ]
        streams.append(((stream["codec_name"], stream["sample_rate"], stream["channels"]), packets))
    return streams


def video_timing(path):
    raw = run(FFPROBE, "-v", "error", "-select_streams", "v:0", "-show_frames", "-show_streams",
              "-show_entries", "stream=time_base,r_frame_rate:frame=pts,duration", "-of", "json", path)
    result = json.loads(raw)
    timebase = Fraction(result["streams"][0]["time_base"])
    assert Fraction(result["streams"][0]["r_frame_rate"]) == 25
    for index, frame in enumerate(result["frames"]):
        assert abs(Fraction(frame["pts"]) * timebase - Fraction(index, 25)) <= timebase


def generate(path, count, audio=None, clean=False, vfr=False, compression=None, rate="30", model=None,
             native_variation=False, shifted_origin=False):
    if model is not None:
        p, k, phase = model
        label = f"floor((N*{k}+{phase})/{p})"
    else:
        label = "N" if clean else "N-floor((N+3)/6)"
    detail = "+eq(N,33)*eq(X,0)*eq(Y,0)" if native_variation else ""
    chroma = "108+48*eq(N,39)" if native_variation else "108"
    source = (f"nullsrc=s=48x32:r={rate},format=yuv420p,"
              f"geq=lum='24+mod(({label})*73,207)+mod(X+Y,7){detail}':cb='{chroma}':cr=145")
    if vfr:
        source += ",setpts='if(gte(N,400),PTS+2,PTS)'"
    if shifted_origin:
        source += ",setpts=PTS+3"
    args = ["-copyts"] if shifted_origin else []
    args += ["-f", "lavfi", "-i", source]
    if audio:
        args += ["-f", "lavfi", "-i", "sine=frequency=377:sample_rate=48000:duration=30.333",
                 "-itsoffset", "0.125", "-f", "lavfi", "-i", "sine=frequency=633:sample_rate=48000:duration=30.333"]
    args += ["-frames:v", str(count), "-map", "0:v", "-fps_mode", "passthrough"]
    if compression:
        args += ["-c:v", "libx264", "-crf", compression, "-preset", "ultrafast", "-threads", "1"]
    else:
        args += ["-c:v", "ffv1", "-threads", "1"]
    if audio:
        args += ["-map", "1:a", "-map", "2:a", "-c:a", audio]
    ffmpeg(*args, "-avoid_negative_ts", "disabled", path)


def verify_plugins(scratch, clip):
    plugins = scratch / "trusted"
    plugins.mkdir()
    module = plugins / "a01.so"
    run(CXX, "-std=c++20", "-O2", "-fPIC", "-shared", "-fvisibility=hidden",
        "-I", ROOT + "/include", ROOT + "/algorithms/a01.cpp", "-o", str(module))
    with module.open("rb") as binary:
        dependencies = binary.read()
    assert b"libcliprepair.so" not in dependencies and b"libavformat.so" not in dependencies
    assert b"libavcodec.so" not in dependencies and b"libswscale.so" not in dependencies
    shutil.copy(A05, plugins / "a05.so")
    data = json.loads(run(CLI, "analyze", clip, "--plugin-directory", str(plugins),
                          "--algorithm", "nanotank.a01", "--output", "json"))
    assert [entry["id"] for entry in data["algorithms"]] == ["nanotank.a01"]
    assert data["cadence"] is None and not data["plan"]["keep_indices"]
    broken = scratch / "broken.cpp"
    bad = plugins / "broken.so"
    broken.write_text('extern "C" int unrelated() { return 0; }\n')
    run(CXX, "-shared", "-fPIC", str(broken), "-o", str(bad))
    failed(CLI, "analyze", clip, "--plugin-directory", str(plugins), contains="missing cliprepair_algorithm_query")
    broken.write_text('#include <cliprepair/plugin.h>\n'
                      'extern "C" const cr_plugin_v1* cliprepair_algorithm_query(uint32_t, uint32_t) '
                      '{ static const cr_plugin_v1 d = {sizeof(d), 999}; return &d; }\n')
    run(CXX, "-shared", "-fPIC", "-I", ROOT + "/include", str(broken), "-o", str(bad))
    failed(CLI, "analyze", clip, "--plugin-directory", str(plugins), contains="Incompatible algorithm ABI")
    shutil.copy(module, bad)
    failed(CLI, "analyze", clip, "--plugin-directory", str(plugins), contains="Duplicate algorithm ID")


def main():
    with tempfile.TemporaryDirectory(prefix="cliprepair-p2-media-") as work:
        scratch = Path(work)
        # Quoted metacharacters must survive as literal path components.
        source = str(scratch / "source '$(exit 77)'.mkv")
        report = str(scratch / "report.json")
        script = str(scratch / "command.sh")
        sample = str(scratch / "sample '$(exit 77)'.mkv")
        full = str(scratch / "full.mkv")
        count = 910
        generate(source, count, audio="pcm_s16le")
        source_bytes = Path(source).read_bytes()
        run(CLI, "analyze", source, "--output", "command", "--threads", "2",
            "--output-file", script, "--analysis-output", report, "--sample-output", sample, "--full-output", full)
        data = json.loads(Path(report).read_text())
        model = data["cadence"]["model"]
        assert model == {"kind": "fixed", "period": 6, "kept_per_period": 5, "phase": 3}
        assert data["source"]["sha256"] == hashlib.sha256(source_bytes).hexdigest()
        assert data["source"]["file_size_bytes"] == len(source_bytes)
        assert data["coverage"]["validated_pairs"] == count - 1
        keep = [i for i in range(count) if i % 6 != 3]
        assert data["plan"]["keep_indices"] == keep
        assert data["plan"]["remove_indices"] == [i for i in range(count) if i % 6 == 3]
        assert data["plan"]["output_rate"] == {"numerator": 25, "denominator": 1}
        assert len(data["source"]["audio"]) == 2

        failed("sh", script, "sample", contains="--approve")
        renamed = source + ".renamed"
        Path(source).rename(renamed)
        Path(source).write_bytes(bytes([source_bytes[0] ^ 1]) + source_bytes[1:])
        failed("sh", script, "sample", "--approve", contains="SHA-256 mismatch")
        assert not Path(sample).exists()
        # A distinct inode with the original bytes remains valid.
        Path(source).write_bytes(source_bytes)
        run("sh", script, "sample", "--approve")
        Path(full).symlink_to(source)
        failed("sh", script, "full", "--approve", contains="already exists")
        Path(full).unlink()
        Path(full).hardlink_to(source)
        failed("sh", script, "full", "--approve", contains="already exists")
        Path(full).unlink()
        run("sh", script, "full", "--approve")
        failed("sh", script, "full", "--approve", contains="already exists")
        original = frame_hashes(source)
        first = (count - 600) // 2
        assert frame_hashes(sample) == [original[i] for i in keep if first <= i < first + 600]
        assert frame_hashes(full) == [original[i] for i in keep]
        video_timing(sample)
        video_timing(full)
        assert not audio_packets(sample)
        source_audio, output_audio = audio_packets(source), audio_packets(full)
        assert len(source_audio) == len(output_audio) == 2
        for expected, actual in zip(source_audio, output_audio):
            assert expected[0] == actual[0] and len(expected[1]) == len(actual[1])
            for original_packet, copied in zip(expected[1], actual[1]):
                assert original_packet[0] == copied[0]
                assert all(abs(a - b) <= Fraction(1, 1000)
                           for a, b in zip(original_packet[1:], copied[1:]))
        assert source_audio[1][1][0][1] > source_audio[0][1][0][1]
        assert Path(source).read_bytes() == source_bytes
        failed(CLI, "analyze", source, "--output", "json", "--output-file", source, contains="already exists")
        verify_plugins(scratch, source)

        clean = str(scratch / "clean.mkv")
        generate(clean, 300, clean=True)
        failed(CLI, "analyze", clean, "--output", "command", contains="unambiguous")
        static = str(scratch / "static.mkv")
        ffmpeg("-f", "lavfi", "-i", "color=c=gray:s=48x32:r=30", "-frames:v", "200",
               "-threads", "1", "-c:v", "ffv1", static)
        failed(CLI, "analyze", static, "--output", "command", contains="unambiguous")
        varied = str(scratch / "vfr.mkv")
        generate(varied, 600, vfr=True)
        failed(CLI, "analyze", varied, "--output", "command", contains="timing-compatible")
        shifted = str(scratch / "shifted.mkv")
        generate(shifted, 600, shifted_origin=True)
        shifted_plan = json.loads(run(CLI, "analyze", shifted, "--output", "json"))["plan"]
        assert shifted_plan["verified_cfr"] and not shifted_plan["zero_origin"]
        assert shifted_plan["endpoint_compatible"]
        failed(CLI, "analyze", shifted, "--output", "command", contains="verified zero video origin")

        native = str(scratch / "native-variation.mkv")
        generate(native, 600, native_variation=True)
        report = json.loads(run(CLI, "analyze", native, "--raster-width", "8", "--output", "json"))
        tiny_change, chroma_change = 33, 39
        exact_pair, color_motion, native_unit_variation = 4, 64, 256
        for index in (tiny_change, chroma_change):
            pair = report["pairs"][index - 1]
            assert pair[1] == 0 and pair[9] == 1, pair
            assert not (report["frames"][index][3] & exact_pair)
        assert report["frames"][tiny_change][3] & native_unit_variation
        assert report["frames"][chroma_change][3] & color_motion
        assert tiny_change in report["plan"]["remove_indices"]
        assert chroma_change in report["plan"]["keep_indices"]
        assert report["plan"]["unresolved_conflicts"] == [chroma_change]

        aac = str(scratch / "aac.mp4")
        # Remux the same video stream's decoded frames into H.264 and encode both audio streams to AAC.
        ffmpeg("-i", source, "-map", "0:v", "-map", "0:a", "-c:v", "libx264",
               "-threads", "1", "-preset", "ultrafast", "-crf", "0", "-c:a", "aac", aac)
        failed(CLI, "analyze", aac, "--output", "command", contains="compatible PCM")
        generated_sample = run(CLI, "analyze", aac, "--output", "command", "--command-scope", "sample")
        assert " -an " in generated_sample and " -c:a copy" not in generated_sample

        for name, rate, ratio in (("25-30", "30", (6, 5, 0)), ("30-60", "60", (2, 1, 0)),
                                  ("24-30", "30", (5, 4, 0)), ("ntsc", "60", (1001, 500, 500)),
                                  ("25-ntsc", "60000/1001", (2400, 1001, 173))):
            exact_mp4_rate = name == "25-ntsc"
            path = str(scratch / (name + (".mp4" if exact_mp4_rate else ".mkv")))
            p, k, phase = ratio
            length = 600 if p < 100 else (6000 if p == 1001 else 12000)
            generate(path, length, rate=rate, model=ratio, compression="0" if exact_mp4_rate else None)
            detected = json.loads(run(CLI, "analyze", path, "--output", "json"))
            assert detected["cadence"]["supported"], name
            assert detected["plan"]["output_rate"] == {
                "numerator": (Fraction(rate) * k / p).numerator,
                "denominator": (Fraction(rate) * k / p).denominator,
            }, (name, detected["cadence"], detected["plan"]["output_rate"], detected["plan"]["reasons"])
            expected_keep = [0] + [i for i in range(1, length)
                                   if (i * k + phase) // p != ((i - 1) * k + phase) // p]
            assert detected["plan"]["keep_indices"] == expected_keep, name
            if exact_mp4_rate:
                assert detected["cadence"]["exact_ratio_ambiguous"] and detected["plan"]["review_required"]
                report_path = scratch / "ambiguous-cadence.json"
                report_path.write_text(json.dumps(detected))
                repair = [CLI, "repair", path, "--analysis-file", str(report_path),
                          "--destination", str(scratch / "ambiguous-repair.mp4"), "--encoder", "h264", "--output", "json"]
                failed(*repair, contains="matching rate confirmation")
                proposed = detected["plan"]["output_rate"]
                repair += ["--confirm-rate", f"{proposed['numerator']}/{proposed['denominator']}"]
                if detected["cadence"]["phase_ambiguous"]:
                    failed(*repair, contains="phase requires explicit confirmation")
                    repair += ["--confirm-phase", str(detected["cadence"]["model"]["phase"])]
                binding = json.loads(run(*repair))
                assert binding["review_note"] == ""

        compressed = str(scratch / "compressed.mkv")
        generate(compressed, 360, compression="45")
        compressed_data = json.loads(run(CLI, "analyze", compressed, "--output", "json"))
        expected_remove = [i for i in range(1, 360) if i % 6 == 3]
        assert set(compressed_data["plan"]["remove_indices"]).issubset(expected_remove)


if __name__ == "__main__":
    main()
