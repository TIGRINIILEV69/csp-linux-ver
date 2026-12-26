"""Local snapshots of Paint settings and materials. No Wine registry or account folders."""
from datetime import datetime
from pathlib import Path
import shutil
import tempfile


def user_data(profile):
    users = profile.drive / "users"
    # Wine can use a different user name from the current Linux session.
    matches = [p for p in users.glob("*/AppData/Roaming/CELSYSUserData")
               if p.is_dir() and p.resolve().is_relative_to(users.resolve())]
    if not matches:
        raise RuntimeError("Open Paint once and close it to initialize your material library.")
    if len(matches) > 1:
        names = ", ".join(sorted(p.relative_to(users).parts[0] for p in matches))
        raise RuntimeError(f"Found libraries of several Wine users ({names}). Move all but one out of {users}.")
    return matches[0]


def copy_data(src, dst):
    def skip_symlinks(folder, files):
        return [f for f in files if (Path(folder) / f).is_symlink()]
    shutil.copytree(src, dst, ignore=skip_symlinks)


def snapshot(profile, report):
    source = user_data(profile)
    profile.backups.mkdir(parents=True, exist_ok=True, mode=0o700)
    name = datetime.now().strftime("%Y-%m-%d_%H-%M-%S-%f")
    with tempfile.TemporaryDirectory(dir=profile.backups) as tmp:
        report("Copying brushes, materials and Paint settings")
        copy_data(source, Path(tmp) / "library")
        Path(tmp, "library").rename(profile.backups / name)
    return name


def backup(profile, report=print):
    with profile.maintenance():
        snapshot(profile, report)
        report("Library backed up")


def restore(profile, name, report=print):
    with profile.maintenance():
        source = profile.backups / name
        if (not name or Path(name).name != name or source.is_symlink()
                or (source / "CELSYS").is_symlink() or not (source / "CELSYS").is_dir()
                or source.resolve().parent != profile.backups.resolve()):
            raise ValueError("Choose a valid backup for this release.")
        target = user_data(profile)
        if target.is_symlink():
            raise ValueError("Cannot replace a linked library.")
        snapshot(profile, report)
        report("Restoring material library")
        with tempfile.TemporaryDirectory(dir=target.parent) as tmp:
            new, old = Path(tmp, "new"), Path(tmp, "old")
            copy_data(source, new)
            target.rename(old)
            try:
                new.rename(target)
            except BaseException:
                old.rename(target)
                raise
        report("Restored library. Previous data saved as a new backup.")
