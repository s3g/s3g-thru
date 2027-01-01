// Keep the versioned HTML links usable offline and when the GitHub API is unavailable.
(async () => {
  try {
    const response = await fetch("https://api.github.com/repos/s3g/s3g-thru/releases/latest");
    if (!response.ok) return;
    const {tag_name: tag, assets} = await response.json();
    if (!/^v\d+\.\d+\.\d+$/.test(tag)) return;
    const name = "s3g-thru-module.tar.gz";
    const file = assets.find(a => a.name === name);
    if (!file || !(file.size > 0)) return;
    const base = "https://github.com/s3g/s3g-thru/releases";
    const url = base + "/download/" + tag + "/" + name;
    document.querySelector(".download-file").href = url;
    document.getElementById("notes").href = base + "/tag/" + tag;
    document.getElementById("version").textContent = tag + " · " + (file.size / 1e6).toFixed(1) + " MB";
    const checksum = document.getElementById("checksum");
    if (assets.some(a => a.name === name + ".sha256")) checksum.href = url + ".sha256";
    else { checksum.previousSibling.remove(); checksum.remove(); }
  } catch { /* Keep the packaged links. */ }
})();
