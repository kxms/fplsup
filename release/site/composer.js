(() => {
  "use strict";
  const labels = {
    zh: {
      title: "相机工具下载",
      guide: "网页版手册",
      intro: "选择启动方式和所需功能，下载对应的 SD 卡包。",
      crop: "XPan 与 1.17× 裁切",
      cropDesc: "65:24 宽幅与中央裁切。可保留框外取景，限制对焦区域。新尺寸的 HDR 待实拍确认。",
      eyefocus: "眼部对焦辅助",
      eyefocusDesc: "左右键选择人脸或眼睛。手动对焦时可跟随眼睛放大，合焦后显示绿色提示。",
      camerainfo: "相机信息",
      camerainfoDesc: "手动保存设置和最近 8 张照片的处理参数到 SD 卡，不含照片内容。",
      trapfocus: "陷阱对焦",
      trapfocusDesc: "开启后，目标进入对焦区或合焦时自动拍摄。请用单张模式，每次开机默认关闭。",
      history: "更新记录",
      testing: "测试",
      testNote: "以下模块供自愿试用，默认关闭。建议一次只试一个，先备份照片。如有问题，请在对应 PR 反馈。",
      moduleHelp: "裁切、眼部对焦辅助、相机信息和测试模块需要一种 LUT 以加载 fpSup 菜单。开机后进入「系统 → fpSup」设置。更新或停用时请移走旧功能 BIN，保留 LUT 和配置。",
      capacity: `最多可加载 ${window.FPL_FEATURE_LIMIT} 个独立模块，请减少选择。`,
      flicker: "防频闪与行噪修正",
      flickerDesc: "调整自动快门，减轻灯光条带和行噪。修正会影响 DNG 和 JPEG。",
      autofocus: "相位追焦 AF-C",
      autofocusDesc: "可选均衡、稳定或追踪。十字标记请另选眼部对焦辅助。",
      grain: "胶片颗粒",
      grainDesc: "分别为色彩模式和 LUT 设置 JPEG 颗粒大小及强度。",
      monofilter: "黑白滤镜",
      monofilterDesc: "为黑白模式添加黄、橙、红、绿、蓝五种滤镜。",
      halation: "胶片光晕",
      halationDesc: "在 JPEG 的高亮边缘加入红橙色光晕。",
      doubleexp: "双重曝光",
      doubleexpDesc: "使用原厂 DNG+JPEG 先后拍两张，第二张 JPEG 合成两次曝光。两份 RAW 均保留。",
      highlight: "高光保护",
      highlightDesc: "在 P、A、S 挡自动降低曝光，减少大面积 RAW 高光溢出。",
      feedback: "反馈",
      testLabel: "测试 · ",
      photo: "照片功能", hybrid: "混合变焦", hybridDesc: "拧动变焦环连续裁切，取景和 JPG 同步。可选 2× 或 3× 上限。",
      photoNote: "照片功能包含两种启动方式，请保留一种 LUT。取景工具可自由选择。包含实验性 M 挡和 B 门 500 秒上限。",
      photoHelp: "混合变焦请使用 STILL、3:2、9.5K 或 6.2K，原厂裁切设为 1.00×。",
      hdrSetup: "在画质菜单选 HDR 或 DNG+H，在「系统 → fpSup → HDR」调节强度和画质。",
      hybridSetup: "在「系统 → fpSup → Hybrid Zoom (Photo)」开启混合变焦，设置广角端保护和焦距显示。",
      hdrDesc: "适配实际裁切范围，支持 Fine、Normal、Basic。可只存 HDR JPG，或另存 DNG。",
      startup: "启动方式", tools: "相机功能", instant: "瞬间启动", fast: "快速启动",
      instantDesc: "正常关机再开机时缩短加载时间。",
      fastDesc: "首次成功启动并正常关机后，可加速断电后的冷启动。",
      lutDesc: "机内导入和转换 .cube，在 COLOR 菜单选择。",
      lutOriginal: "原版 LUT", lutAdjustments: "新版 LUT",
      lutAdjustmentsDesc: "支持相机原厂的影调、对比度、锐度和饱和度调节。",
      desqueeze: "反挤压", desqueezeDesc: "按 1.33×、1.6× 或 2× 校正取景比例，照片和视频保留镜头的压缩比例。",
      zoom: "放大", zoomDesc: "单指轻点放大取景画面。",
      flip: "屏幕镜像／翻转", flipDesc: "镜像、旋转 180°，或同时应用两种效果。",
      hdr: "Ultra HDR 照片",
      usb: "USB 开发工具", devDesc: "启用热加载，暂停 USB 照片传输。",
      package: "所选卡包", download: "下载 ZIP", unavailable: "卡包暂不可用",
      chooseStartup: "请选择一种启动方式",
      install: "安装", installOne: "先确认相机是 SIGMA fp L，固件版本 3.02，并备份 SD 卡上的原有文件。",
      installTwo: "解压 ZIP，把 SD 文件夹里的内容复制到 SD 卡根目录。",
      installThree: "正常开机后，按所选功能的说明操作。",
      installLut: "把 .cube 直接放进 SD 卡根目录下的 fpSup/LUT/，没有 LUT 文件夹就新建。开机后在「系统 → fpSup → LUT Manager」开启并等待转换，再在 COLOR 里选择。卡包自带暖黄色 Amber17Unit，输入范围预设为 0–1。",
      displayHelp: "显示功能随卡开机加载，可在 STILL 模式的 Tools 菜单调整。",
      instantNote: "首次从 SD 卡加载。正常关机再开机后，才使用瞬间启动。",
      fastNote: "首次成功启动后正常关机，保存冷启动缓存。需要恢复时，包内提供对应步骤。",
      bothNote: "首次成功开机后正常关机，为热启动和冷启动做好准备。",
      readme: "完整说明", preview: "预览版说明", source: "对应源码 ZIP", upstream: "基于 fpSup 上游项目",
    },
    en: {
      title: "Camera tools",
      guide: "Online guide",
      intro: "Choose startup modes and features to build your SD card package.",
      crop: "XPan and 1.17× crop",
      cropDesc: "Keep the area outside the crop visible and limit focus points to the frame. HDR at the new size awaits camera testing.",
      eyefocus: "Eye Focus",
      eyefocusDesc: "Choose a face or eye with the arrow keys. In MF, magnification follows the eye and green indicates focus.",
      camerainfo: "Camera Info",
      camerainfoDesc: "Save settings and processing details for the last eight shots to the card on request. No images are included.",
      trapfocus: "Trap Focus",
      trapfocusDesc: "Automatically shoot when a subject enters the area or comes into focus. Use single drive. Resets to Off at startup.",
      history: "Release history",
      testing: "Testing",
      testNote: "Opt-in modules for community testing. Back up your photos, try one at a time and report results on the linked PR.",
      moduleHelp: "Crop, Eye Focus, Camera Info and testing modules use a LUT profile for the fpSup menu. Configure under SYSTEM → fpSup. Move old feature BINs off the card before updating or disabling. Keep LUTs and settings.",
      capacity: `Select up to ${window.FPL_FEATURE_LIMIT} feature modules.`,
      flicker: "Flicker and row noise",
      flickerDesc: "Adjust automatic shutter speeds and reduce banding and row noise in DNG and JPEG.",
      autofocus: "Phase-detection AF-C",
      autofocusDesc: "Balanced, Stable and Tracking modes. Select Eye Focus separately for the crosshair.",
      grain: "Film grain",
      grainDesc: "Set JPEG grain strength and size per color mode or LUT.",
      monofilter: "Monochrome filters",
      monofilterDesc: "Yellow, orange, red, green and blue filters for Monochrome.",
      halation: "Halation",
      halationDesc: "Add a red-orange glow around bright edges in JPEGs.",
      doubleexp: "Double exposure",
      doubleexpDesc: "Use stock DNG+JPEG. Two shots blend into the second JPEG while both RAW files are kept.",
      highlight: "Highlight Guard",
      highlightDesc: "Reduce exposure in P, A and S to protect large bright areas in RAW.",
      feedback: "Feedback",
      testLabel: "Testing · ",
      photo: "Photo features", hybrid: "Hybrid Zoom", hybridDesc: "Turn the zoom ring for matching live view and JPEG framing. Choose a 2× or 3× limit.",
      photoNote: "Photo features include both startup modes and require one LUT version. Display tools are optional. Includes the experimental 500-second limit for M and Bulb.",
      photoHelp: "For Hybrid Zoom, use STILL, 3:2, 9.5K or 6.2K and 1.00× native crop.",
      hdrSetup: "Select HDR or DNG+H in Image Quality and adjust strength and quality under SYSTEM → fpSup → HDR.",
      hybridSetup: "Enable Hybrid Zoom (Photo) under SYSTEM → fpSup and choose wide-angle behavior and focal length display.",
      hdrDesc: "Follows the JPEG crop at Fine, Normal or Basic. Save an HDR JPEG alone or with a DNG.",
      startup: "Startup", tools: "Camera tools", instant: "Instant Start", fast: "Fast Start",
      instantDesc: "Speeds up a normal power-switch restart.",
      fastDesc: "Speeds up cold boots after the first successful boot and shutdown.",
      lutDesc: "Import and convert .cube files on camera, then select them in COLOR.",
      lutOriginal: "Original LUT", lutAdjustments: "New LUT",
      lutAdjustmentsDesc: "Supports the camera’s built-in Tone, contrast, sharpness, and saturation controls.",
      desqueeze: "Desqueeze", desqueezeDesc: "Correct live view at 1.33×, 1.6× or 2×. Photos and videos keep the lens’s squeezed aspect ratio.",
      zoom: "Tap to Zoom", zoomDesc: "Tap the screen with one finger to magnify live view.",
      flip: "Screen Mirror / Flip", flipDesc: "Mirror the display, rotate it 180°, or apply both.",
      hdr: "Ultra HDR Photos",
      usb: "USB developer tools", devDesc: "Enable hot-loading and suspend USB photo transfer.",
      package: "Your package", download: "Download ZIP", unavailable: "Package unavailable",
      chooseStartup: "Choose a startup mode",
      install: "Install", installOne: "Confirm SIGMA fp L firmware 3.02 and back up the files already on your SD card.",
      installTwo: "Unzip the download and copy the contents of the SD folder to the card root.",
      installThree: "Power on normally and follow the instructions for your selected tools.",
      installLut: "Put .cube files directly in fpSup/LUT/ on the SD card. Create the LUT folder if needed. On the camera, enable the file in SYSTEM → fpSup → LUT Manager, wait for conversion, then select the LUT in COLOR. The package includes Amber17Unit, a warm yellow LUT with a 0–1 input range.",
      displayHelp: "Display tools load from the card at power-on. Adjust them on the STILL Tools menu.",
      instantNote: "The first boot loads from the SD card. Instant Start takes effect on a normal power-switch restart.",
      fastNote: "Shut down normally after the first successful boot to save the cold-start cache. Recovery steps are included.",
      bothNote: "Shut down normally after the first successful boot to prepare both startup paths.",
      readme: "Full instructions", preview: "Preview notes", source: "Corresponding source ZIP", upstream: "Based on fpSup",
    },
  };
  const form = document.querySelector("#composer");
  const button = document.querySelector("#download");
  const available = window.FPL_PACKAGES || {};
  const hasLutAdjustments = Object.keys(available).some((key) => key.includes("-lut-adjustments-"));
  const originalLut = form.elements.lut;
  const newLut = form.elements.lut_adjustments;
  const hdrBox = form.elements.hdr;
  document.querySelector("#lut-adjustments-option").hidden = !hasLutAdjustments;
  newLut.disabled = !hasLutAdjustments;
  const {hybrid} = form.elements;
  const hasPhoto = ["hdr", "hybrid", "both"].every(mode =>
    ["lut", "lut-adjustments"].every(lut => ["", "-dev"].every(suffix =>
      available[`photo-${mode}-${lut}-none${suffix}`])));
  document.querySelector("#photo-options").hidden = !hasPhoto;
  document.querySelector("#hybrid-option").hidden = !hasPhoto;
  hybrid.disabled = !hasPhoto;
  const modules = window.FPL_ADDONS || {};
  const tests = document.querySelector("#test-modules");
  const regular = document.querySelector("#regular-modules");
  for (const [name, {pr, testing}] of Object.entries(modules)) {
    const label = document.createElement("label");
    label.className = "option";
    label.innerHTML = '<input type="checkbox" data-addon><span><strong></strong><small></small></span>';
    label.querySelector("input").name = name;
    label.querySelector("strong").dataset.text = name;
    label.querySelector("small").dataset.text = name + "Desc";
    if (!testing) {
      regular.append(label);
      continue;
    }
    const row = document.createElement("div");
    row.className = "test-row";
    const link = document.createElement("a");
    link.target = "_blank";
    link.rel = "noopener noreferrer";
    link.href = "https://github.com/kxms/fplsup/pull/" + pr;
    link.textContent = "PR #" + pr;
    row.append(label, link);
    tests.append(row);
  }
  document.querySelector("#testing").hidden = !tests.childElementCount;
  if (regular.childElementCount && !hasPhoto) document.querySelector("#photo-options").hidden = false;
  const bundled = ["instant", "fast"].map(name => form.elements[name]);
  let previous;
  let automaticLut = false;
  let language = new URLSearchParams(location.search).get("lang") === "en" ? "en" : "zh";

  let selected;
  let job;
  const status = document.createElement("p");
  status.className = "note";
  status.setAttribute("role", "status");
  status.hidden = true;
  button.after(status);

  button.addEventListener("click", async event => {
    const pkg = selected;
    if (!pkg?.entries) return;
    event.preventDefault();
    if (job) return;
    const token = job = {};
    button.setAttribute("aria-disabled", "true");
    button.setAttribute("aria-busy", "true");
    status.hidden = false;
    status.textContent = language === "zh" ? "正在组包并校验…" : "Building and verifying ZIP…";
    try {
      const blob = await window.assembleCard(pkg);
      if (job !== token) return;
      const link = document.createElement("a");
      link.href = URL.createObjectURL(blob);
      link.download = pkg.file;
      document.body.append(link);
      link.click();
      link.remove();
      setTimeout(() => URL.revokeObjectURL(link.href), 60000);
      status.hidden = true;
    } catch (error) {
      if (job !== token) return;
      console.error(error);
      status.textContent = language === "zh" ? "组包或校验失败，请重新下载。" : "Build or verification failed. Please retry.";
    } finally {
      if (job === token) {
        job = null;
        button.removeAttribute("aria-busy");
        button.setAttribute("aria-disabled", "false");
      }
    }
  });

  function update(event) {
    const hdr = hasPhoto && hdrBox.checked;
    const zoom = hasPhoto && hybrid.checked;
    const mode = zoom ? (hdr ? "both" : "hybrid") : (hdr ? "hdr" : "");
    const extras = [...form.querySelectorAll("[data-addon]:checked")].map(el => el.name);
    const needLut = !!mode || extras.length > 0;
    document.querySelector("#module-help").hidden = !extras.length;
    document.querySelector("#photo-note").hidden = !mode;
    if (mode && !previous) {
      previous = bundled.map(box => box.checked);
      bundled.forEach(box => { box.checked = true; box.disabled = true; });
    } else if (!mode && previous) {
      bundled.forEach((box, i) => { box.checked = previous[i]; box.disabled = false; });
      previous = undefined;
    }
    if (!needLut && automaticLut) {
      originalLut.checked = false;
      automaticLut = false;
    }
    if (event?.target === newLut || event?.target === originalLut) automaticLut = false;
    if (needLut && !originalLut.checked && !newLut.checked) {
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
    const prefix = mode ? `photo-${mode}` : boot;
    const key = [prefix, lutKey, display.join("-") || "none", ...(developer ? ["dev"] : [])].join("-");
    const overflow = display.length + Number(hdr) + Number(zoom) + extras.length > window.FPL_FEATURE_LIMIT;
    const warning = document.querySelector("#capacity");
    warning.hidden = !overflow;
    warning.textContent = overflow ? t.capacity : "";
    const base = available[key];
    const pkg = base?.entries && !overflow ? window.withModules(base, extras) : null;
    tests.querySelectorAll("a").forEach(link => link.title = t.feedback + " · " + link.textContent);
    document.documentElement.lang = language === "zh" ? "zh-CN" : "en";
    document.querySelectorAll("[data-text]").forEach((el) => { el.textContent = t[el.dataset.text]; });
    document.querySelectorAll("[data-lang]").forEach((el) => {
      el.setAttribute("aria-pressed", String(el.dataset.lang === language));
    });
    const list = [...starts.map((name) => t[name]), ...(lutLabel ? [lutLabel] : []),
      ...display.map((name) => t[name]),
      ...(hdr ? [t.hdr] : []),
      ...(zoom ? [t.hybrid] : []),
      ...extras.map(name => (modules[name].testing ? t.testLabel : "") + t[name]),
      ...(developer ? [t.usb] : [])];
    document.querySelector("#selected-tools").replaceChildren(...list.map((label) => {
      const li = document.createElement("li");
      li.textContent = label;
      return li;
    }));
    document.querySelector("#file-name").textContent = pkg ? pkg.file : "";
    document.querySelector("#file-size").textContent = pkg ? `${Math.ceil(pkg.bytes / 1024)} KB` : "";
    if (selected?.file !== pkg?.file) {
      selected = pkg;
      job = null;
      status.hidden = true;
      button.removeAttribute("aria-busy");
    }
    if (pkg?.entries) {
      button.href = "#download";
      button.removeAttribute("download");
    } else {
      button.removeAttribute("href");
      button.removeAttribute("download");
      button.textContent = overflow ? t.download : boot ? t.unavailable : t.chooseStartup;
    }
    button.setAttribute("aria-disabled", String(!pkg || !!job));
    document.querySelector("#mode-note").textContent = t[`${boot}Note`] || "";
    document.querySelector("#display-help").hidden = !display.length;
    document.querySelector("#display-help").textContent = t.displayHelp;
    document.querySelector("#hdr-help").hidden = !hdr && !zoom;
    document.querySelector("#hdr-help").textContent = mode
      ? [zoom && t.photoHelp, hdr && t.hdrSetup, zoom && t.hybridSetup].filter(Boolean).join(" ") : "";
    document.querySelector("[data-text=installThree]").textContent = lutLabel ? t.installLut : t.installThree;
    document.querySelector("#guide").href = "../../#" + language + "/index";
    document.querySelector("#readme").href = language === "zh" ? "README.zh-CN.md" : "README.en.md";
  }

  form.addEventListener("change", update);
  document.querySelectorAll("[data-lang]").forEach((button) => {
    button.addEventListener("click", () => { language = button.dataset.lang; update(); });
  });
  update();
})();
