"""Paired OpenGL submission measurements. Run from the repository root after a Release build."""
import csv
import json
import os
from pathlib import Path
import subprocess
import sys

out = Path(sys.argv[1] if len(sys.argv) > 1 else ".local/benchmarks/instancing")
out.mkdir(parents=True, exist_ok=True)
exe = Path("build-ci-msvc/Release/Iris.exe").resolve()
model = Path("assets/models/sphere.obj").resolve()
env = {k: v for k, v in os.environ.items() if not k.startswith(("IRIS_", "MYRENDERER_", "VK_"))}
env.update(IRIS_STATE_DIRECTORY=str(out.resolve() / "state"), IRIS_BENCHMARK_FRAME_TRACE="1",
           MYRENDERER_INSTANCE_STRESS="1", MYRENDERER_FRUSTUM_CULLING="0", MYRENDERER_LOD="0",
           MYRENDERER_RENDER_PATH="0", MYRENDERER_MSAA="4", MYRENDERER_HIDE_SELECTION_OUTLINE="1",
           MYRENDERER_RENDER_WIDTH="1280", MYRENDERER_RENDER_HEIGHT="720",
           MYRENDERER_BENCHMARK_WARMUP="60", MYRENDERER_BENCHMARK_FRAMES="300")
fields = ["buildId", "cpuFrameP50Ms", "cpuFrameP95Ms", "gpuFrameP50Ms", "gpuFrameP95Ms",
          "gpuFrameMeasurements", "drawCalls", "renderedInstanceTriangles"]
with (out / "runs.csv").open("w", newline="") as stream:
    writer = csv.writer(stream)
    writer.writerow(["pose", "round", "batch", *fields, "over16.7ms", "renderHz"])
    for pose in ("static", "orbit"):
        if pose == "orbit":
            env["IRIS_BENCHMARK_PT_MOTION"] = "1"
        for rep in range(1, 4):
            for batch in ((0, 1) if rep % 2 else (1, 0)):
                path = out.resolve() / f"{pose}-{rep}-{batch}.json"
                print(path.name, flush=True)
                env.update(MYRENDERER_INSTANCE_OPTIMIZATION=str(batch), MYRENDERER_BENCHMARK_OUTPUT=str(path))
                with path.with_suffix(".log").open("w") as log:
                    subprocess.run([exe, model], env=env, stdout=log, stderr=subprocess.STDOUT, check=True)
                data = json.loads(path.read_text())
                frames = data["frameTrace"][60:]
                if (len(frames) != 300 or data["instanceOptimizationEnabled"] != bool(batch)
                        or not data["gpuTimingValid"] or data["stressInstanceCount"] != 2500
                        or (frames[0]["yaw"] != frames[-1]["yaw"]) != (pose == "orbit")):
                    raise RuntimeError(f"Unexpected workload in {path}")
                duration = frames[-1]["swapReturnedSeconds"] - frames[0]["frameStartSeconds"]
                writer.writerow([pose, rep, batch, *(data[key] for key in fields),
                                 sum(f["cpuMs"] > 16.7 for f in frames), round(len(frames) / duration, 2)])
                stream.flush()
