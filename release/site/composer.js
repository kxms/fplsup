(() => {
  "use strict";
  const labels = {
    zh: {
      photo: "照片功能", hybrid: "混合变焦", hybridDesc: "拧动变焦环连续裁切，取景和 JPG 同步。可选 2× 或 3× 上限。",
      legacy: "使用旧版 HDR", legacyDesc: "仅限 9.5K Fine，可自由选择启动方式、LUT 和取景工具。",
      photoNote: "新版照片功能包含两种启动方式和全部取景工具，请保留一种 LUT。取消勾选可恢复之前的组合。",
      photoHelp: "使用 STILL、3:2、9.5K 或 6.2K，原厂裁切设为 1.00×。",
      hdrSetup: "在画质菜单选 HDR 或 DNG+H，在「系统 → fpSup → HDR」调节强度和画质。",
      hybridSetup: "在「系统 → fpSup → Hybrid Zoom (Photo)」开启混合变焦，设置广角端保护和焦距显示。",
      photoHdr: "9.5K 和 6.2K，支持 Fine、Normal、Basic。可只存 HDR JPG，或另存 DNG。",
      startup: "启动方式", tools: "相机功能", instant: "瞬间启动", fast: "快速启动",
      instantDesc: "正常关机再开机时缩短加载时间。",
      fastDesc: "首次成功启动并正常关机后，可加速断电后的冷启动。",
      lutDesc: "机内导入和转换 .cube，在 COLOR 菜单选择。",
      lutOriginal: "原版 LUT", lutAdjustments: "新版 LUT",
      lutAdjustmentsDesc: "支持相机原厂的影调、对比度、锐度和饱和度调节。",
      desqueeze: "反挤压", desqueezeDesc: "按 1.33×、1.6× 或 2× 校正取景比例，照片和视频保留镜头的压缩比例。",
      zoom: "放大", zoomDesc: "单指轻点放大取景画面。",
      flip: "屏幕镜像／翻转", flipDesc: "镜像、旋转 180°，或同时应用两种效果。",
      hdr: "Ultra HDR 照片", hdrDesc: "支持 61 MP Fine。可只存 HDR JPG，或同时保存 DNG。",
      usb: "USB 开发工具", devDesc: "查看槽位状态、热加载模块、卸载并回收槽位。",
      package: "所选卡包", download: "下载 ZIP", unavailable: "卡包暂不可用",
      chooseStartup: "请选择一种启动方式",
      install: "安装", installOne: "先确认相机是 SIGMA fp L，固件版本 3.02，并备份 SD 卡上的原有文件。",
      installTwo: "解压 ZIP，把 SD 文件夹里的内容复制到 SD 卡根目录。",
      installThree: "正常开机后，按所选功能的说明操作。",
      installLut: "把 .cube 直接放进 SD 卡根目录下的 fpSup/LUT/，没有 LUT 文件夹就新建。开机后在「系统 → fpSup → LUT Manager」开启并等待转换，再在 COLOR 里选择。卡包自带暖黄色 Amber17Unit，输入范围预设为 0–1。",
      displayHelp: "显示功能随卡开机加载，可在 STILL 模式的 Tools 菜单调整。",
      hdrHelp: "在 STILL 设为 61 MP（9.5K、3:2），从画质菜单选 HDR 或 DNG+H。在「系统 → fpSup → HDR Strength」选择 Mild、Bright 或 Strong。",
      instantNote: "首次从 SD 卡加载。正常关机再开机后，才使用瞬间启动。",
      fastNote: "首次成功启动后正常关机，保存冷启动缓存。需要恢复时，包内提供对应步骤。",
      bothNote: "首次成功开机后正常关机，为热启动和冷启动做好准备。",
      readme: "完整说明", preview: "本地发布预览", upstream: "基于 fpSup 上游项目",
    },
    en: {
      photo: "Photo features", hybrid: "Hybrid Zoom", hybridDesc: "Turn the zoom ring for matching live view and JPEG framing. Choose a 2× or 3× limit.",
      legacy: "Use legacy HDR", legacyDesc: "9.5K Fine only. Choose startup modes, LUTs and display tools individually.",
      photoNote: "New photo features include both startup modes and all display tools. Keep one LUT version selected. Clear the photo options to restore your choices.",
      photoHelp: "Use STILL, 3:2, 9.5K or 6.2K and 1.00× native crop.",
      hdrSetup: "Select HDR or DNG+H in Image Quality and adjust strength and quality under SYSTEM → fpSup → HDR.",
      hybridSetup: "Enable Hybrid Zoom (Photo) under SYSTEM → fpSup and choose wide-angle behavior and focal length display.",
      photoHdr: "9.5K or 6.2K at Fine, Normal or Basic. Save an HDR JPEG alone or with a DNG.",
      startup: "Startup", tools: "Camera tools", instant: "Instant Start", fast: "Fast Start",
      instantDesc: "Speeds up a normal power-switch restart.",
      fastDesc: "Speeds up cold boots after the first successful boot and shutdown.",
      lutDesc: "Import and convert .cube files on camera, then select them in COLOR.",
      lutOriginal: "Original LUT", lutAdjustments: "New LUT",
      lutAdjustmentsDesc: "Supports the camera’s built-in Tone, contrast, sharpness, and saturation controls.",
      desqueeze: "Desqueeze", desqueezeDesc: "Correct live view at 1.33×, 1.6× or 2×. Photos and videos keep the lens’s squeezed aspect ratio.",
      zoom: "Tap to Zoom", zoomDesc: "Tap the screen with one finger to magnify live view.",
      flip: "Screen Mirror / Flip", flipDesc: "Mirror the display, rotate it 180°, or apply both.",
      hdr: "Ultra HDR Photos", hdrDesc: "Supports 61 MP Fine. Save an HDR JPEG on its own or with a DNG.",
      usb: "USB developer tools", devDesc: "Check slots, hot-load modules, and unload and reclaim slots.",
      package: "Your package", download: "Download ZIP", unavailable: "Package unavailable",
      chooseStartup: "Choose a startup mode",
      install: "Install", installOne: "Confirm SIGMA fp L firmware 3.02 and back up the files already on your SD card.",
      installTwo: "Unzip the download and copy the contents of the SD folder to the card root.",
      installThree: "Power on normally and follow the instructions for your selected tools.",
      installLut: "Put .cube files directly in fpSup/LUT/ on the SD card. Create the LUT folder if needed. On the camera, enable the file in SYSTEM → fpSup → LUT Manager, wait for conversion, then select the LUT in COLOR. The package includes Amber17Unit, a warm yellow LUT with a 0–1 input range.",
      displayHelp: "Display tools load from the card at power-on. Adjust them on the STILL Tools menu.",
      hdrHelp: "In STILL, set 61 MP (9.5K, 3:2) and choose HDR or DNG+H in Image Quality. Choose Mild, Bright or Strong under SYSTEM → fpSup → HDR Strength.",
      instantNote: "The first boot loads from the SD card. Instant Start takes effect on a normal power-switch restart.",
      fastNote: "Shut down normally after the first successful boot to save the cold-start cache. Recovery steps are included.",
      bothNote: "Shut down normally after the first successful boot to prepare both startup paths.",
      readme: "Full instructions", preview: "Local release preview", upstream: "Based on fpSup",
    },
  };
  const form = document.querySelector("#composer");
  const button = document.querySelector("#download");
  const available = window.FPL_PACKAGES || {};
  const hasLutAdjustments = Object.keys(available).some((key) => key.includes("-lut-adjustments-"));
  const hasHdr = Object.keys(available).some((key) => key.endsWith("-uhdr") || key.includes("-uhdr-"));
  const originalLut = form.elements.lut;
  const newLut = form.elements.lut_adjustments;
  const hdrBox = form.elements.hdr;
  document.querySelector("#lut-adjustments-option").hidden = !hasLutAdjustments;
  newLut.disabled = !hasLutAdjustments;
  const {hybrid, legacy} = form.elements;
  const hasPhoto = ["hdr", "hybrid", "both"].every(mode =>
    ["lut", "lut-adjustments"].every(lut => ["", "-dev"].every(suffix =>
      available[`photo-${mode}-${lut}${suffix}`])));
  document.querySelector("#photo-options").hidden = !hasHdr && !hasPhoto;
  document.querySelector("#hybrid-option").hidden = !hasPhoto;
  hybrid.disabled = !hasPhoto;
  const bundled = ["instant", "fast", "desqueeze", "zoom", "flip"].map(name => form.elements[name]);
  let previous;
  let automaticLut = false;
  let language = "zh";

  function update(event) {
    const hdr = hdrBox.checked && (hasPhoto || hasHdr);
    const zoom = hasPhoto && hybrid.checked;
    const allowLegacy = hasHdr && hasPhoto && hdr && !zoom;
    document.querySelector("#legacy-option").hidden = !allowLegacy;
    if (!allowLegacy) legacy.checked = false;
    const mode = zoom ? (hdr ? "both" : "hybrid") : (hdr && hasPhoto && !legacy.checked ? "hdr" : "");
    document.querySelector("#photo-note").hidden = !mode;
    if (mode && !previous) {
      previous = bundled.map(box => box.checked);
      bundled.forEach(box => { box.checked = true; box.disabled = true; });
    } else if (!mode && previous) {
      bundled.forEach((box, i) => { box.checked = previous[i]; box.disabled = false; });
      previous = undefined;
      if (automaticLut) originalLut.checked = false;
      automaticLut = false;
    }
    if (event?.target === newLut || event?.target === originalLut) automaticLut = false;
    if (mode && !originalLut.checked && !newLut.checked) {
      automaticLut = event?.target !== newLut && event?.target !== originalLut;
      (event?.target === newLut ? newLut : originalLut).checked = true;
    }
    if (originalLut.checked && newLut.checked) {
      if (event?.target === newLut && hasLutAdjustments) originalLut.checked = false;
      else newLut.checked = false;
    }
    const t = labels[language];
    const starts = ["instant", "fast"].filter((name) => form.elements[name].checked);
    const boot = starts.length === 2 ? "both" : starts[0];
    const display = ["desqueeze", "zoom", "flip"].filter((name) => form.elements[name].checked);
    const developer = form.elements.developer.checked;
    const lutKey = hasLutAdjustments && newLut.checked ? "lut-adjustments" : originalLut.checked ? "lut" : "none";
    const lutLabel = {lut: t.lutOriginal, "lut-adjustments": t.lutAdjustments}[lutKey];
    const key = mode ? `photo-${mode}-${lutKey}${developer ? "-dev" : ""}` : [boot, lutKey, display.join("-") || "none", ...(hdr ? ["uhdr"] : []), ...(developer ? ["dev"] : [])].join("-");
    const pkg = available[key];
    document.documentElement.lang = language === "zh" ? "zh-CN" : "en";
    document.querySelectorAll("[data-text]").forEach((el) => { el.textContent = t[el.dataset.text]; });
    document.querySelectorAll("[data-lang]").forEach((el) => {
      el.setAttribute("aria-pressed", String(el.dataset.lang === language));
    });
    const list = [...starts.map((name) => t[name]), ...(lutLabel ? [lutLabel] : []),
      ...display.map((name) => t[name]),
      ...(hdr ? [legacy.checked ? t.legacy : t.hdr] : []),
      ...(zoom ? [t.hybrid] : []),
      ...(developer ? [t.usb] : [])];
    document.querySelector("#selected-tools").replaceChildren(...list.map((label) => {
      const li = document.createElement("li");
      li.textContent = label;
      return li;
    }));
    document.querySelector("#file-name").textContent = pkg ? pkg.file : "";
    document.querySelector("#file-size").textContent = pkg ? `${Math.ceil(pkg.bytes / 1024)} KB` : "";
    if (pkg) {
      button.href = `downloads/${pkg.file}`;
      button.download = pkg.file;
    } else {
      button.removeAttribute("href");
      button.removeAttribute("download");
      button.textContent = boot ? t.unavailable : t.chooseStartup;
    }
    button.setAttribute("aria-disabled", String(!pkg));
    document.querySelector("#mode-note").textContent = t[`${boot}Note`] || "";
    document.querySelector("#display-help").hidden = !display.length;
    document.querySelector("#display-help").textContent = t.displayHelp;
    document.querySelector("#hdr-help").hidden = !hdr && !zoom;
    document.querySelector("[data-text=hdrDesc]").textContent = hasPhoto && !legacy.checked ? t.photoHdr : t.hdrDesc;
    document.querySelector("#hdr-help").textContent = mode
      ? [t.photoHelp, hdr && t.hdrSetup, zoom && t.hybridSetup].filter(Boolean).join(" ") : t.hdrHelp;
    document.querySelector("[data-text=installThree]").textContent = lutLabel ? t.installLut : t.installThree;
    document.querySelector("#readme").href = language === "zh" ? "README.zh-CN.md" : "README.en.md";
  }

  form.addEventListener("change", update);
  document.querySelectorAll("[data-lang]").forEach((button) => {
    button.addEventListener("click", () => { language = button.dataset.lang; update(); });
  });
  update();
})();
