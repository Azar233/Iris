"""R0 frozen baseline: serial timing, interactive polling, and separate diagnostics."""
import argparse
import hashlib
import json
import subprocess
import threading
import time
from pathlib import Path

from MeasureSponzaPerformance import ROOT, digest, scene_inputs
from MeasureGpuDenoiseDelivery import clean_environment, scene_document, telemetry

SCENES = ['sponza-atrium', 'stanford-glass', 'stanford-opaque']


def cases(phase):
    if phase == 'timing':
        for scene in SCENES:
            for mode in ['raw', 'accumulated', 'denoised']:
                for motion in ['static', 'moving']:
                    for repeat in [1, 2]:
                        yield scene, 'pt', mode, motion, repeat, 30
        for backend in ['raster', 'rq']:
            for motion in ['static', 'moving']:
                for repeat in [1, 2]:
                    yield SCENES[0], backend, 'raw', motion, repeat, 30
    elif phase == 'interactive':
        for scene in SCENES:
            for motion in ['moving', 'static']:
                for mode in (['raw', 'denoised'] if motion == 'moving' else ['denoised']):
                    for repeat in [1, 2]:
                        yield scene, 'pt', mode, motion, repeat, 30 if motion == 'moving' else 1000
    elif phase == 'diagnostic':
        for scene in SCENES:
            yield scene, 'pt', 'denoised', 'moving', 1, 30
        yield SCENES[0], 'raster', 'raw', 'moving', 1, 30


def write(path, data):
    path.write_text(json.dumps(data, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')


def run(exe, out, phase, case, identity, visible_window=False):
    scene, backend, mode, motion, repeat, frames = case
    name = f'{phase}-{scene}-{backend}-{mode}-{motion}-{repeat}'
    report_path, marker = out / (name + '.json'), out / (name + '-run.json')
    if marker.exists():
        record = json.loads(marker.read_text(encoding='utf-8'))
        assert record['exeSha256'] == identity and digest(report_path) == record['reportSha256']
        assert record.get('windowVisibleRequested', False) == visible_window
        return record
    # A failed attempt is evidence, not a reason to overwrite and retry in place.
    if report_path.exists() or (out / (name + '.log')).exists():
        raise RuntimeError(f'Incomplete attempt retained: {name}; diagnose before choosing a new protocol directory')
    assert digest(exe) == identity, 'Executable changed during measurement'
    doc = scene_document(scene, 4, mode)
    path = out / (name + '.myscene')
    write(path, doc)
    env = clean_environment()
    env.update(IRIS_VULKAN_DISABLE_VALIDATION='1', IRIS_VULKAN_DISABLE_VSYNC='1',
               IRIS_BENCHMARK_FRAME_TRACE='1', MYRENDERER_BENCHMARK_WARMUP='4',
               MYRENDERER_BENCHMARK_FRAMES=str(frames), MYRENDERER_BENCHMARK_OUTPUT=str(report_path),
               MYRENDERER_MSAA='1', MYRENDERER_RENDER_WIDTH='1280', MYRENDERER_RENDER_HEIGHT='720',
               MYRENDERER_EDITOR_WINDOW_WIDTH='1920', MYRENDERER_EDITOR_WINDOW_HEIGHT='1080',
               MYRENDERER_ANIMATION_TIME='0', IRIS_STATE_DIRECTORY=str(out / (name + '-state')),
               IRIS_BENCHMARK_SHADOWS='0', IRIS_BENCHMARK_RAY_QUERY='1' if backend == 'rq' else '0',
               IRIS_BENCHMARK_PT_SPP='65536' if phase == 'interactive' else ('1' if motion == 'moving' else '64'))
    env['IRIS_VULKAN_PATH_TRACER' if backend == 'pt' else 'IRIS_VULKAN_RASTER'] = '1'
    if visible_window:
        env['IRIS_BENCHMARK_VISIBLE_WINDOW'] = '1'
    if motion == 'moving':
        env['IRIS_BENCHMARK_PT_MOTION'] = '1'
    if phase == 'interactive':
        env['IRIS_GPU_PT_ASYNC_TEST'] = '1'
    if phase == 'diagnostic':
        env['IRIS_R0_DIAGNOSTICS'] = str(out / (name + '-events.jsonl'))
    if phase in ['timing', 'diagnostic'] and repeat == 1 and backend == 'pt':
        env['IRIS_BENCHMARK_PT_EXPORT'] = str(out / name)
    samples, finished = [telemetry()], threading.Event()

    def poll():
        while not finished.wait(1):
            samples.append(telemetry())

    thread = threading.Thread(target=poll, daemon=True)
    thread.start()
    started = time.monotonic()
    print('BEGIN ' + name, flush=True)
    try:
        with (out / (name + '.log')).open('w', encoding='utf-8') as log:
            result = subprocess.run([str(exe), str(path)], cwd=ROOT, env=env, stdout=log,
                                    stderr=subprocess.STDOUT, timeout=600)
    finally:
        finished.set()
        thread.join(timeout=6)
    assert result.returncode == 0, (name, result.returncode)
    report = json.loads(report_path.read_text(encoding='utf-8'))
    assert (report['width'], report['height']) == (1280, 720)
    assert not report['vsync'] and not report['validationEnabled']
    assert report['cpuFrameMeasurements'] == frames and len(report['frameTrace']) == frames + 4
    rows = report['frameTrace'][4:]
    if 'windowVisible' in report:
        assert report['windowVisible'] == visible_window
        assert all(r['windowVisible'] == visible_window for r in rows)
    elif visible_window:
        raise RuntimeError('Executable does not report window visibility; rebuild before visible-window measurement')
    assert all(r['cpuMs'] > 0 and not r['validationErrors'] for r in rows)
    if backend == 'pt':
        assert report['ptDepth'] == 4 and report['ptSeed'] == 20261026
        if phase != 'interactive':
            assert report['gpuFrameMeasurements'] == frames
            assert all(r['displayUploads'] == 1 and r['gpuTimingSynchronous'] for r in rows)
        else:
            assert report['ptAsynchronousPreview'] and report['gpuFrameMeasurements'] > 0
    if motion == 'moving':
        assert all(r['cameraInputSeconds'] > 0 for r in rows)
    record = dict(name=name, phase=phase, scene=scene, backend=backend, mode=mode, motion=motion,
                  windowVisibleRequested=visible_window,
                  focusedFrameFraction=sum(r.get('windowFocused', False) for r in rows)/len(rows),
                  repeat=repeat, exeSha256=identity, reportSha256=digest(report_path),
                  processSeconds=time.monotonic()-started, adapterTelemetry=samples,
                  cpuP50=report['cpuFrameP50Ms'], cpuP95=report['cpuFrameP95Ms'])
    write(marker, record)
    print(f'PASS {name}: CPU P50/P95 {record["cpuP50"]:.3f}/{record["cpuP95"]:.3f} ms', flush=True)
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--exe', type=Path, default=ROOT / 'build-ci-msvc/Release/Iris.exe')
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--phase', choices=['timing', 'interactive', 'diagnostic', 'all'], default='all')
    parser.add_argument('--visible-window', action='store_true', help='Show the benchmark window; records visibility/focus without changing smoke or normal application defaults')
    args = parser.parse_args()
    exe, out = args.exe.resolve(), args.output.resolve()
    out.mkdir(parents=True, exist_ok=True)
    phases = ['timing', 'interactive', 'diagnostic']
    protocol = dict(version=2, exeSha256=digest(exe), runnerSha256=digest(Path(__file__)),
                    windowVisibleRequested=args.visible_window,
                    cases={phase:list(cases(phase)) for phase in phases}, width=1280, height=720,
                    window=[1920,1080], depth=4, seed=20261026, warmup=4,
                    scenes={s:scene_inputs('assets/benchmarks/m3c/' + s + '.myscene') for s in SCENES},
                    shaders={p.name:digest(p) for p in (ROOT/'shaders/vulkan').glob('*') if p.is_file()},
                    notes=['timing waits for completion; interactive uses production polling',
                           'diagnostic events are excluded from performance baselines',
                           'moving yaw=authored+.2degrees*(frame+1)',
                           'latency is software camera change to GL swap return, not physical input-to-photon',
                           'fixed CPU frame counts can yield different completed-SPP counts; report both'])
    protocol_path = out / 'protocol.json'
    if protocol_path.exists():
        assert json.loads(protocol_path.read_text(encoding='utf-8')) == protocol
    else:
        write(protocol_path, protocol)
    for phase in phases if args.phase == 'all' else [args.phase]:
        records = [run(exe, out, phase, case, protocol['exeSha256'], args.visible_window) for case in cases(phase)]
        write(out / (phase + '-summary.json'), records)


if __name__ == '__main__':
    main()
