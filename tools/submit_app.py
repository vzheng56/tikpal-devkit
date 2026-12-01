#!/usr/bin/env python3
"""kit submit: packs one version of an app for review and, the kit signed in (kit login), uploads and submits it.

  submit_app.py <kit> <app> [--notes <text>] [--no-upload] [--miniapp-only] [--no-check] [--heap <file>]
                [--out <file>] [--url <site>] [--lang zh|en]

The package (<slug>-<version>.tikpal, a zip) holds the program, not the source (只交程序, format 2): app.json, the
release image built here (firmware/), what it was built with from build-release (build/: the ELF, its map, the build's
description and settings, and the bootloader, partition table and 应用码 number when there are), the 小程序's zip,
kit check's output and what else the developer adds (report/heap.json from --heap, report/ai-selfreview.json,
report/shots/*.png), and submission.json listing each file with its SHA-256 (Tikpal's contract,
packages/contracts/src/submissions.ts). No repository is needed and nothing is pushed: the version is built from a
clean commit, whose number goes in for the developer's own record (they keep each released version's source).

It never changes the repository. Signed in, it then uploads the package and submits it to the developer platform with
--notes (what this version does, shown to users), and prints the submission's number; `kit status` follows it (both in
developer.py). --no-upload, or not signed in, only packs, as before: the package is uploaded on the site or with the
MCP's create_upload then. --miniapp-only packs a version that changes only the 小程序 (no image, no build, no kit
check). --no-check packs without running kit check. Standard library only.
"""
import datetime
import hashlib
import io
import json
import os
import re
import subprocess
import sys
import zipfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import developer  # noqa: E402

FORMAT = 2
# build-release's files that go into build/ beside the ELF and its map: the first three every build has
BUILD_REQUIRED = ["project_description.json", "flasher_args.json", "sdkconfig"]
BUILD_OPTIONAL = ["bootloader/bootloader.bin", "partition_table/partition-table.bin", "yk_voice_code.txt"]
PACKAGE_MAX = 30 * 1024 * 1024
FILES_MAX = 5000
SHOTS_MAX = 8
SEMVER = re.compile(r"^(0|[1-9]\d{0,3})\.(0|[1-9]\d{0,4})\.(0|[1-9]\d{0,5})$")
# Zip entries get one fixed time, so the same files always make the same package.
FIXED_TIME = (1980, 1, 1, 0, 0, 0)


class Stop(Exception):
    pass


def git(cwd, *args):
    r = subprocess.run(["git", "-c", "safe.directory=*", "-C", cwd, *args], capture_output=True, text=True)
    return r.stdout.strip() if r.returncode == 0 else None


def sha256_of(data):
    return hashlib.sha256(data).hexdigest()


def read_json(path, what):
    try:
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError) as e:
        raise Stop(f"{what} 读不了：{e}")


def miniapp_part(app, slug):
    """The 小程序's zip as `npm run build` left it (miniapp/<slug>-<version>.zip), and its version."""
    manifest = read_json(os.path.join(app, "miniapp", "manifest.json"), "miniapp/manifest.json")
    version = manifest.get("version", "")
    if manifest.get("slug") != slug or not SEMVER.match(str(version)):
        raise Stop(f"miniapp/manifest.json 的 slug 要是 {slug}、version 要是三段式版本号")
    path = os.path.join(app, "miniapp", f"{slug}-{version}.zip")
    if not os.path.exists(path):
        raise Stop(f"没找到 miniapp/{slug}-{version}.zip：在 miniapp/ 里 npm run build 打一个")
    data = open(path, "rb").read()
    try:
        with zipfile.ZipFile(io.BytesIO(data)) as z:
            inside = json.loads(z.read("manifest.json"))
    except (KeyError, ValueError, zipfile.BadZipFile):
        raise Stop(f"miniapp/{slug}-{version}.zip 不是打包工具打的（里面没有 manifest.json）：重新 npm run build")
    if inside.get("version") != version or not inside.get("files"):
        raise Stop(f"miniapp/{slug}-{version}.zip 不是现在这个版本打的：重新 npm run build")
    return version, f"miniapp/{slug}-{version}.zip", data


def firmware_part(app, version):
    """The release image (./kit build --release) and what it was built with, by their paths in the package: the image
    under firmware/, the ELF, its map and the build's files under build/. The ELF has to be the one the image was made
    from: its SHA-256 is in the image's app description."""
    build = os.path.join(app, "build-release")
    desc = read_json(os.path.join(build, "project_description.json"), "build-release（先 ./kit build --release）")
    if desc.get("project_version") != version:
        raise Stop(f"build-release 是 {desc.get('project_version')} 编的，不是 {version}：重新 ./kit build --release")
    name, elf = os.path.basename(desc.get("app_bin", "")), os.path.basename(desc.get("app_elf", ""))
    if not name or not elf.endswith(".elf"):
        raise Stop("build-release 的 project_description.json 不全：重新 ./kit build --release")
    image = open(os.path.join(build, name), "rb").read() if os.path.isfile(os.path.join(build, name)) else b""
    if len(image) < 0x200 or image[0] != 0xE9:
        raise Stop(f"{name} 不是 ESP 应用镜像：重新 ./kit build --release")
    files = {f"firmware/{name}": image}
    for i, rel in enumerate([elf, elf[:-4] + ".map"] + BUILD_REQUIRED + BUILD_OPTIONAL):
        path = os.path.join(build, *rel.split("/"))
        if os.path.isfile(path):
            files[f"build/{rel}"] = open(path, "rb").read()
        elif i < 2 + len(BUILD_REQUIRED):
            raise Stop(f"build-release 里没有 {rel}：重新 ./kit build --release")
    if hashlib.sha256(files[f"build/{elf}"]).digest() not in image:
        raise Stop(f"build-release 的 {elf} 不是编出 {name} 的那份：重新 ./kit build --release")
    return f"firmware/{name}", f"build/{elf}", f"build/{elf[:-4]}.map", files


def run_check(kit, app):
    """kit check, as ./kit check runs it: its whole output goes into the report; it has to pass."""
    r = subprocess.run([sys.executable, os.path.join(kit, "tools", "check_app.py"), kit, app], capture_output=True, text=True)
    out = r.stdout + r.stderr
    if r.returncode:
        raise Stop("./kit check 没过，改完再 ./kit submit：\n" + out.rstrip())
    return out


def made_at():
    now = datetime.datetime.now().astimezone().replace(microsecond=0)
    return now.isoformat()


def pack(kit, app, miniapp_only=False, no_check=False, heap=None, platform=None):
    """(file name, package bytes, submission.json) for the app at `app`; Stop says why not."""
    kit_info = read_json(os.path.join(kit, "devkit.json"), "devkit.json")
    spec = read_json(os.path.join(app, "app.json"), "app.json")
    slug, version = spec.get("slug", ""), spec.get("version", "")
    if not slug or not SEMVER.match(str(version)):
        raise Stop("app.json 要有 slug 和三段式的 version")

    if git(app, "status", "--porcelain", "--untracked-files=no"):
        raise Stop("有没提交的改动：交的程序要从一个提交编出来，这一版的源码你自己留好。提交、重新 ./kit build --release，再 ./kit submit")
    commit = git(app, "rev-parse", "HEAD")
    if not commit:
        raise Stop("这里不是一个有提交的 git 仓库")
    devkit = os.path.join(app, "devkit")
    tag = git(devkit, "describe", "--tags", "--exact-match") if os.path.isdir(devkit) else None
    kit_commit = git(devkit, "rev-parse", "HEAD") if tag else None
    if not tag or not re.match(r"^v\d{1,3}\.\d{1,3}$", tag) or git(devkit, "status", "--porcelain"):
        raise Stop("devkit/ 不在开发包的正式版本上，或者被改过：./kit update <版本> 换回去，提交以后再交")

    files = {"app.json": open(os.path.join(app, "app.json"), "rb").read()}
    manifest = {"format": FORMAT, "slug": slug, "parts": [], "commit": commit, "devkit": {"tag": tag, "commit": kit_commit}}
    if not miniapp_only:
        if not no_check:
            files["report/kit-check.txt"] = run_check(kit, app).encode("utf-8")
        path, elf, mapfile, built_files = firmware_part(app, version)
        files.update(built_files)
        data = built_files[path]
        built = "linux" if (platform or sys.platform).startswith("linux") else "mac"
        manifest["parts"].append("firmware")
        manifest["firmware"] = {"version": version, "file": path, "size": len(data), "sha256": sha256_of(data), "built": built,
                                "ciSha256": None, "elf": elf, "map": mapfile}
    has_miniapp = "miniapp" in spec or os.path.exists(os.path.join(app, "miniapp", "manifest.json"))
    if miniapp_only and not has_miniapp:
        raise Stop("--miniapp-only，但这个应用没有小程序（app.json 没有 miniapp 一段）")
    if has_miniapp:
        if "miniapp" not in spec:
            raise Stop("有 miniapp/，app.json 却没有 miniapp 一段：照 kit miniapp new 打出来的那段补上")
        m_version, path, data = miniapp_part(app, slug)
        files[path] = data
        manifest["parts"].append("miniapp")
        manifest["miniapp"] = {"version": m_version, "file": path, "size": len(data), "sha256": sha256_of(data)}

    if heap:
        files["report/heap.json"] = json.dumps(read_json(heap, "--heap 的文件"), ensure_ascii=False, indent=2).encode("utf-8")
    self_review = os.path.join(app, "ai-selfreview.json")
    if os.path.exists(self_review):
        files["report/ai-selfreview.json"] = json.dumps(read_json(self_review, "ai-selfreview.json"), ensure_ascii=False, indent=2).encode("utf-8")
    shots = os.path.join(app, "shots")
    if os.path.isdir(shots):
        pngs = sorted(n for n in os.listdir(shots) if n.lower().endswith(".png"))
        if len(pngs) > SHOTS_MAX:
            raise Stop(f"shots/ 里有 {len(pngs)} 张截图，最多 {SHOTS_MAX} 张")
        for n in pngs:
            if not re.match(r"^[A-Za-z0-9._-]{1,80}$", n):
                raise Stop(f"截图的文件名 {n} 只用字母、数字和 . _ -")
            files[f"report/shots/{n}"] = open(os.path.join(shots, n), "rb").read()

    manifest["files"] = {name: sha256_of(data) for name, data in sorted(files.items())}
    manifest["kit"] = kit_info["version"]
    manifest["madeAt"] = made_at()
    if len(files) + 1 > FILES_MAX:
        raise Stop(f"包里文件太多：{len(files) + 1} 个，最多 {FILES_MAX} 个")

    out = io.BytesIO()
    with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
        body = json.dumps(manifest, ensure_ascii=False, indent=2).encode("utf-8") + b"\n"
        for name, data in [("submission.json", body)] + sorted(files.items()):
            info = zipfile.ZipInfo(name, FIXED_TIME)
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o644 << 16
            z.writestr(info, data)
    package = out.getvalue()
    if len(package) > PACKAGE_MAX:
        raise Stop(f"提交包 {len(package)} 字节，超过 {PACKAGE_MAX}（30 MB）：大文件（录音、视频）别放进仓库")
    name_version = version if not miniapp_only else manifest["miniapp"]["version"]
    return f"{slug}-{name_version}.tikpal", package, manifest


def main(argv):
    if len(argv) < 3:
        print(__doc__.strip().splitlines()[2].strip())
        return 2
    kit, app, rest = argv[1], argv[2], argv[3:]
    opts = {"miniapp_only": False, "no_check": False, "heap": None}
    out = notes = site = lang = None
    upload = True
    i = 0
    while i < len(rest):
        a = rest[i]
        if a in ("--miniapp-only", "--no-check"):
            opts[a[2:].replace("-", "_")] = True
        elif a == "--no-upload":
            upload = False
        elif a in ("--ci-sha", "--image"):
            print(f"✗ {a} 不用了：交的是这台机器上 ./kit build --release 编出来的程序，连同它的 ELF 和 map。编好直接 ./kit submit")
            return 2
        elif a in ("--out", "--heap", "--notes", "--url", "--lang") and i + 1 < len(rest):
            i += 1
            if a == "--out":
                out = rest[i]
            elif a == "--notes":
                notes = rest[i].strip()
            elif a == "--url":
                site = rest[i]
            elif a == "--lang":
                lang = rest[i]
            else:
                opts[a[2:].replace("-", "_")] = rest[i]
        else:
            print(f"kit submit：不认识 {a}")
            return 2
        i += 1
    # Signed in, it goes on to submit: what this version does is asked for before anything is packed.
    signed = None
    if upload:
        try:
            signed = developer.signed_in(developer.default_site(site))
        except ValueError as e:
            print(f"✗ {e}")
            return 2
    if signed and not notes:
        print(f"✗ 交审要写这一版做了什么（给用户看，{developer.NOTES_MAX} 字以内）：./kit submit --notes '……'。只打包不交：./kit submit --no-upload")
        return 2
    if notes and len(notes) > developer.NOTES_MAX:
        print(f"✗ --notes 超过 {developer.NOTES_MAX} 字")
        return 2
    try:
        name, package, manifest = pack(kit, app, **opts)
    except Stop as e:
        print(f"✗ {e}")
        return 1
    path = out or os.path.join(app, name)
    with open(path, "wb") as f:
        f.write(package)
    print(f"· 只交程序，不交源码。提交号 {manifest['commit']}（这一版的源码你自己留好），开发包 {manifest['devkit']['tag']}")
    if "firmware" in manifest:
        fw = manifest["firmware"]
        built = sorted(p[len("build/"):] for p in manifest["files"] if p.startswith("build/"))
        print(f"· 固件 {fw['version']}：{os.path.basename(fw['file'])}，SHA-256 {fw['sha256']}；连同编译产物 {len(built)} 个（{', '.join(built)}）")
    if "miniapp" in manifest:
        print(f"· 小程序 {manifest['miniapp']['version']}：{manifest['miniapp']['size']} 字节")
    if not signed:
        print(f"✓ 打好了：{path}（{len(package)} 字节）。")
        if upload:
            print("  没登录，没上传：./kit login 以后再 ./kit submit --notes '这一版做了什么' 就直接交审；也可以到 developer.tikpal.ai 这个应用的「版本」页上传。")
        else:
            print("  没上传（--no-upload）：到 developer.tikpal.ai 这个应用的「版本」页上传，或者用 MCP 的 create_upload、submit_version 交。")
        return 0
    print(f"· 打好了：{path}（{len(package)} 字节），上传、交审……")
    try:
        sub = developer.upload_and_submit(signed, manifest["slug"], package, notes, lang)
    except developer.PlatformError as e:
        print(f"✗ {e.words()}。包在 {path}。")
        for p in e.problems[:50]:
            if isinstance(p, dict):
                where = (p.get("file") or "") + (f":{p['line']}" if p.get("line") else "")
                print(f"  ✗ {where or '包'}  {p.get('code')}  {json.dumps(p.get('params') or {}, ensure_ascii=False)}")
        return 1
    print(f"✓ 交上去了：提交 {sub.get('id')}（{sub.get('state')}）。./kit status 看进度；被退回时它按文件和行列出拦下的问题。")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
