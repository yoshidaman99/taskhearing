# On-device webcam attention detection ("is the user looking at the screen?")

Scope: a local Windows C++20 app (ONNX Runtime + DirectML, no Qt Multimedia, offline). Target: 5-10 fps camera frames, then face + landmarks + head pose/gaze, then a "looking at screen" vs "looking away" decision with per-user calibration. Hardware: i5-12450H CPU or DirectML. Researched 2026-11-26.

## 1. Small ONNX models: sizes, licences, inputs/outputs, cost, download URLs

### Takeaway
YuNet (MIT, OpenCV Zoo) is the obvious face detector. It returns a box plus 5 landmarks and runs in about 1-2 ms per frame on a modern desktop CPU at 320x320. For richer geometry (eyes and iris), the MediaPipe Face Mesh V2 landmark model (Apache-2.0, 256x256 input, 478 landmarks including iris) has community ONNX conversions. 6DRepNet (MIT, head pose) and L2CS-Net (MIT, gaze) are heavier ResNet/RepVGG-class models. Their official weights are PyTorch on Google Drive, so you would export them to ONNX yourself or use third-party ONNX uploads. Check the licence of any community conversion.

### Cited Findings
**YuNet (OpenCV Zoo face_detection_yunet)**
- The files in the directory are `face_detection_yunet_2023mar.onnx` (fp32, fixed input shape), `face_detection_yunet_2023mar_int8.onnx`, `face_detection_yunet_2023mar_int8bq.onnx` (block-quantized int8, block_size=64), and a newer `face_detection_yunet_2026may.onnx`. The 2026may file is a re-export of 2023mar with symbolic (dynamic) height/width and is now the default. — [opencv_zoo YuNet dir](https://github.com/opencv/opencv_zoo/tree/main/models/face_detection_yunet); [README](https://raw.githubusercontent.com/opencv/opencv_zoo/main/models/face_detection_yunet/README.md)
- The 2023mar model works with the OpenCV 4.x DNN engine, which infers on the exact input image shape. The OpenCV 5.x ONNX Runtime engine (`OPENCV_FORCE_DNN_ENGINE=4`) requires dynamic dims, which is why the 2026may re-export exists. — [README](https://raw.githubusercontent.com/opencv/opencv_zoo/main/models/face_detection_yunet/README.md)
- Licence: "All files in this directory are licensed under MIT License." — [opencv_zoo YuNet dir](https://github.com/opencv/opencv_zoo/tree/main/models/face_detection_yunet)
- Accuracy on WIDER Face (Easy/Medium/Hard AP): fp32 0.8844/0.8656/0.7503, block-quant 0.8845/0.8652/0.7504, int8 0.8810/0.8629/0.7503. The quantised versions lose almost nothing. — [opencv_zoo YuNet dir](https://github.com/opencv/opencv_zoo/tree/main/models/face_detection_yunet)
- Detects faces from about 10x10 to 300x300 px. — [README](https://raw.githubusercontent.com/opencv/opencv_zoo/main/models/face_detection_yunet/README.md)
- Download (blob page; append `?raw=true` or use `/raw/` for the file, which is not verified to bypass Git LFS): `https://github.com/opencv/opencv_zoo/blob/main/models/face_detection_yunet/face_detection_yunet_2023mar.onnx` (plus the `_int8` and `_int8bq` variants). Hugging Face mirror: `https://huggingface.co/opencv/face_detection_yunet`. — [opencv_zoo YuNet dir](https://github.com/opencv/opencv_zoo/tree/main/models/face_detection_yunet); [HF mirror README](https://huggingface.co/opencv/face_detection_yunet/blob/main/README.md)
- Output format via OpenCV `FaceDetectorYN::detect` is a [num_faces, 15] matrix: 0-1 bbox top-left x,y; 2-3 w,h; 4-5 right eye; 6-7 left eye; 8-9 nose tip; 10-11 right mouth corner; 12-13 left mouth corner; 14 score. `create()` defaults are score_threshold=0.9, nms_threshold=0.3, top_k=5000. — [OpenCV face.hpp](https://raw.githubusercontent.com/opencv/opencv/4.x/modules/objdetect/include/opencv2/objdetect/face.hpp)
- Speed: the YuNet paper reports about 1.6 ms per frame at 320x320 on an Intel i7-12700K (81.1% mAP WIDER hard, single scale). The opencv_zoo table lists 1.45 ms at 160x120 on an i7-5930K and 6.22 ms on a Raspberry Pi 4B. — [YuNet paper, Springer MIR 2023](https://link.springer.com/10.1007/s11633-023-1423-y); [opencv_zoo benchmark README](https://github.com/opencv/opencv_zoo/blob/master/benchmark/README.md)

**MediaPipe Face Landmarker / Face Mesh**
- The `face_landmarker.task` bundle has three models: a BlazeFace short-range detector (128x128 input), a face landmark model (FaceLandmarker-V2, 256x256 input, 478 3D landmarks), and a blendshape model (input 1x146x2, 52 blendshape scores). All are float16. — [MediaPipe Face Landmarker guide](https://developers.google.com/edge/mediapipe/solutions/vision/face_landmarker)
- An optional output, `output_facial_transformation_matrixes`, gives a 4x4 matrix per face that maps canonical face coordinates to the detected pose, which is a ready-made head pose. It is off by default. — [MediaPipe guide](https://developers.google.com/edge/mediapipe/solutions/vision/face_landmarker)
- Bundle download: `https://huggingface.co/litert-community/MediaPipe-FaceLandmarker/resolve/main/face_landmarker.task`. Model card: `https://huggingface.co/litert-community/MediaPipe-FaceLandmarker`. The .task file holds TFLite models, not ONNX. — [MediaPipe guide](https://developers.google.com/edge/mediapipe/solutions/vision/face_landmarker)
- Blendshape and left/right labels refer to the subject's face, so mirroring the input flips them. — [MediaPipe guide (search summary)](https://developers.google.com/edge/mediapipe/solutions/vision/face_landmarker)
- One ONNX conversion of Face Mesh V2 takes input `[N,256,256,3]` RGB in [0,1] (a rotated face crop) and outputs `[N,1,1,1434]`, which is 478 x (x,y,z) in crop pixels plus a face-presence logit. It is Apache-2.0 and a direct conversion of the Google model. The conversion and parity check are in QtMeshEditor `scripts/export-facecap-onnx.py`. — [HF fernandotonon/QtMeshEditor-facemesh-onnx](https://huggingface.co/fernandotonon/QtMeshEditor-facemesh-onnx)
- Older Face Mesh v1 ports take 192x192 input and output 468 points. An iris pass adds 10 points (indices 468-477). — [Luxonis model card](https://models.luxonis.com/luxonis/mediapipe-face-landmarker/aim_AHWHb5AGeTeUve3J2gk4Sy); [HF Heliosoph/mediapipe-face-onnx](https://huggingface.co/Heliosoph/mediapipe-face-onnx); [MediaPipe face_mesh docs](https://github.com/google-ai-edge/mediapipe/blob/master/docs/solutions/face_mesh.md)

**6DRepNet (head pose)**
- MIT licence, RepVGG-B1g2 backbone, `predict(img)` returns pitch, yaw, roll. Reported MAE is about 3.97° on AFLW2000 (yaw 3.63) and 3.47° on BIWI (2.66° with the 70/30 BIWI protocol). Weights are in a Google Drive folder (`https://drive.google.com/drive/folders/1V1pCV0BEW3mD-B9MogGrz_P91UhTtuE_`). The repo provides no ONNX export, only a PyTorch `convert.py` to the deploy form. — [6DRepNet repo](https://github.com/thohemp/6DRepNet)
- ONNX builds exist from Qualcomm AI Hub (listed MIT) and as community uploads on HF, for example `altunenes/modelsfolder/SixDRepNet.onnx` and `6DRepNet360_Slim.onnx` (about 94 MB). — [Qualcomm SixDRepNet](https://huggingface.co/qualcomm/SixDRepNet); [HF altunenes SixDRepNet.onnx](https://huggingface.co/altunenes/modelsfolder/blob/main/SixDRepNet.onnx); [HF 6DRepNet360_Slim.onnx](https://huggingface.co/altunenes/modelsfolder/blob/main/6DRepNet360_Slim.onnx)

**L2CS-Net (gaze)**
- MIT licence, ResNet50 backbone. Weights such as `L2CSNet_gaze360.pkl` are in a Google Drive folder linked from the README. The repo mentions no ONNX export. — [L2CS-Net repo](https://github.com/Ahmednull/L2CS-Net)
- Paper results: 3.92° mean angular error on MPIIGaze and 10.41° on Gaze360 (full range), 9.02° on the Gaze360 front-facing subset (arXiv 2203.03339, ICIP 2022). A py-feat HF card quotes about 4.16° MPIIFaceGaze and attributes 3.92° to Gaze360, which conflicts with the paper. Trust the paper. — [arXiv 2203.03339](https://arxiv.org/abs/2203.03339); [py-feat/l2cs](https://huggingface.co/py-feat/l2cs)

### Inferences
- Recommended pipeline for CPU: (1) YuNet int8 or fp32 at 320x240 or 320x320, about 2-4 ms on an i5-12450H (extrapolated from the 1.6 ms i7-12700K figure). (2) Optionally, the Face Mesh V2 ONNX on a 256x256 crop for 478 landmarks plus iris. A Face Mesh-class model should cost a few ms on CPU, but no figure was found. At 5-10 fps the total is well under 1% of one core's budget. DirectML is unnecessary for this and may cost more in upload/sync than it saves for such tiny models.
- With ONNX Runtime directly (no OpenCV), the 2026may dynamic-shape YuNet is the easier file to feed arbitrary frame sizes. Its raw outputs are per-stride heads (to my knowledge cls/obj/bbox/kps at strides 8/16/32) that you must decode and NMS yourself, as `FaceDetectorYN` does internally. Confirm the tensor names in Netron.
- L2CS-Net (ResNet50) and 6DRepNet (RepVGG-B1g2, about 94 MB class) are much heavier than YuNet or Face Mesh. They are affordable at 5 fps on CPU, but probably unnecessary (see section 2).
- Face Mesh is Apache-2.0 and YuNet, 6DRepNet and L2CS are MIT, so all are fine to bundle with attribution. Datasets used for training (Gaze360, MPIIGaze, 300W-LP) may have non-commercial terms; check them before shipping.

### Gaps
- No source found for exact file sizes, exact YuNet 2023mar input dims, or ONNX output tensor names.
- No published CPU latency for the Face Mesh V2 ONNX, L2CS-Net or 6DRepNet on an i5-12450H. Benchmark them locally.
- No official ONNX for L2CS-Net was found (no PINTO_model_zoo entry confirmed).
- The licence of the litert-community face_landmarker.task card was not stated on the guide page.

## 2. Is head pose from YuNet's 5 landmarks enough, or is a gaze model needed?

### Takeaway
Head pose alone catches obvious "turned away" events but misses eyes-only glances (phone in lap, second monitor). The best published webcam study finds head-only attention detection much weaker than head plus gaze. A good v1 is head pose from 5 or more landmarks plus eye/iris features from Face Mesh, all calibrated per user. A full gaze model is optional.

### Cited Findings
- Affectiva/Smart Eye ad-attention study (arXiv 2504.06237), real distraction dataset, G-mean / F1: head model only scored 0.570 / 0.384 on desktop; adding the gaze model raised it to 0.788 / 0.531; adding all distractors (speaking, drowsiness, no face) reached 0.829 / 0.585. On mobile the same steps went 0.532/0.420, then 0.797/0.650, then 0.876/0.768. — [arXiv 2504.06237](https://arxiv.org/html/2504.06237v1)
- That study's head model compares normalised yaw and pitch against thresholds and is used when gaze quality is low. Gaze is normalised by subtracting the per-recording mean gaze to compensate for off-centre webcams and multiple screens. Removing normalisation hurt desktop more than mobile because desktop camera placement varies more. — [arXiv 2504.06237](https://arxiv.org/html/2504.06237v1)
- The same paper says head pose tracking is generally more robust than eye gaze tracking, which is why it is used as a fallback. — [arXiv 2504.06237 PDF](https://arxiv.org/pdf/2504.06237)
- A 20-participant lab study comparing browser webcam frameworks with a professional eye tracker found that consumer tools struggle to detect face-hit/face-miss events consistently. — [Robal & Zhao, TU Delft](https://pure.tudelft.nl/ws/portalfiles/portal/69221739/-)
- Webcam gaze accuracy degrades sharply with natural head movement. — [arXiv 1803.11088](https://arxiv.org/pdf/1803.11088); [PMC12734114](https://www.ncbi.nlm.nih.gov/pmc/articles/PMC12734114/)
- The best dedicated head-pose nets reach about 3-4° MAE (6DRepNet) and the best webcam gaze nets about 4° (MPIIGaze) to 10° (Gaze360, unconstrained). — [6DRepNet](https://github.com/thohemp/6DRepNet); [L2CS-Net paper](https://arxiv.org/abs/2203.03339)

### Inferences
- A typical laptop screen subtends roughly ±20-25° horizontally at 50-60 cm. People routinely look at screen corners with only part of the turn done by the head and the rest by the eyes, so yaw/pitch thresholds alone either false-alarm at corners or miss eye-only glances. This is the main argument for adding iris features.
- 5-point head pose: solvePnP with 5 points (2 eyes, nose, 2 mouth corners) against a generic 3D face is noisy, especially for pitch (the nose-mouth geometry is nearly planar) and needs approximate camera intrinsics. Cheap alternatives that per-user calibration makes adequate are 2D proxies: nose offset from the eye midpoint, normalised by inter-ocular distance (yaw proxy), and nose-to-eye-line versus eye-to-mouth ratio (pitch proxy).
- A cheap eye-gaze feature from Face Mesh: the iris centre's position within the eye-corner and lid box (normalised x, y per eye), averaged over both eyes. Combined with head yaw/pitch, this gives about 6-8 features that a per-user classifier can separate well. L2CS-Net is a later upgrade if the eye features prove too noisy.
- Use the face-mesh transformation matrix, solvePnP on 6+ mesh points, or 6DRepNet if you need real angles for UI ("you turned 30° left"). The classifier itself does not need true angles.

### Gaps
- No study found that directly compares 5-landmark head pose with mesh-based or 6DRepNet head pose for screen attention in the same users.
- No published accuracy figure for iris-in-eye-box features on laptop webcams for attention classification specifically.

## 3. Calibration ("train it") and robust "not looking" decisions

### Takeaway
Collect labelled feature samples in a guided calibration. Show a dot at the centre, four corners and edge midpoints ("looking"), then prompts to look at a phone, keyboard, left, right and away ("not looking"). Fit a tiny per-user model, such as a Gaussian with a Mahalanobis-distance threshold or logistic regression. Then smooth over time with dwell timers and hysteresis, and treat no face, multiple faces and low confidence as separate states.

### Cited Findings
- The Affectiva study calibrates its gaze-to-screen regressor with a dot-following task (dot segments labelled on-screen; instruction and off-screen segments labelled off-screen) and a Gradient Boosting Regressor. It estimates desktop screen size from average eye-to-camera distance; removing that step dropped desktop G-mean from 0.740 to 0.726. — [arXiv 2504.06237](https://arxiv.org/html/2504.06237v1)
- Its temporal rules are: no face detected for more than 1 s means "unattended screen"; speaking more than 1 s means inattentive; eye closure over 2 s (excluding smiles, AU6/AU12) means drowsy. It subtracts the per-session mean gaze. It applies no frame-level smoothing filter beyond these windows. — [arXiv 2504.06237](https://arxiv.org/html/2504.06237v1)
- Camera-orientation inference combined face location, head pose and gaze (macro F1 0.91 combined, versus 0.74-0.75 for single cues), which shows that face position in the frame is itself a useful feature. — [arXiv 2504.06237](https://arxiv.org/html/2504.06237v1)
- YuNet's default score threshold is 0.9 and it returns all faces with scores, so multiple faces can be counted directly. — [OpenCV face.hpp](https://raw.githubusercontent.com/opencv/opencv/4.x/modules/objdetect/include/opencv2/objdetect/face.hpp)

### Inferences (design proposal, not sourced)
- Feature vector per frame: head yaw proxy, pitch proxy, roll, face centre x/y (normalised), face size (distance proxy), left/right iris offset x/y (if mesh is used), eye openness (lid distance / eye width), and detector score.
- Calibration: about 2-3 s per target at 5-10 fps for 9 screen targets (about 150-250 positives), plus 4-6 "away" prompts (about 100 negatives). Store only the feature vectors (numbers), never images. Re-calibrate on camera or monitor change, keyed by device symbolic link.
- Classifier options: (a) a one-class Gaussian fit to "looking" samples (mean plus covariance with shrinkage) with a Mahalanobis threshold set from the negatives or a chi-square quantile. This works even with few negatives and handles the variable "away" class. (b) L2-regularised logistic regression on standardised features, trained in milliseconds in C++. Prefer (a) for robustness, and use (b) when the user also gives "away" samples. Add an online drift correction like Affectiva's mean subtraction: slowly update the "looking" mean with high-confidence looking frames.
- Temporal logic: per-frame p(looking), then an EMA (α about 0.3 at 5 fps), then a hysteresis state machine. For example, enter AWAY when p < 0.3 for 3-5 s (dwell) and return to LOOKING when p > 0.6 for about 1 s. Make the dwell user-tunable, since reading a document on the desk is legitimately looking down.
- States: LOOKING, AWAY, NO_FACE (after more than about 1-2 s with no face; treat as "away from desk"), MULTI_FACE (pick the largest/nearest face, the one closest to the calibrated face position and size, and ignore others; optionally flag), and UNCERTAIN (low light or low detector score: suspend judgement rather than nag).
- Glasses: reflections hurt iris landmarks more than face boxes. When iris confidence or eye-region consistency is poor, fall back to the head-only features (as Affectiva falls back to the head model when gaze quality is low). Calibrate with glasses on as worn.
- Low light: track mean frame luminance. Below a threshold, report "camera too dark" instead of AWAY. Optionally apply histogram equalisation before detection.

### Gaps
- No public per-user calibration benchmark for screen-attention classifiers was found. Thresholds and dwell times above are engineering guesses to tune with the user.
- No open-source desktop "focus guard" with documented accuracy was found within the search budget.

## 4. Webcam capture in C++ with Media Foundation (IMFSourceReader)

### Takeaway
Enumerate with `MFEnumDeviceSources` (VIDCAP GUID), create the source, then build a Source Reader with `MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING=TRUE` and request `MFVideoFormat_RGB32` (software YUV to RGB32 conversion is fine at 5-10 fps). Read on a dedicated thread. To release the camera so the LED turns off, release the reader and call `IMFMediaSource::Shutdown()`.

### Cited Findings
- Enumeration: `MFCreateAttributes`, then set `MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE = MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_GUID`, then `MFEnumDeviceSources`, which returns `IMFActivate**`, then `ActivateObject` gives an `IMFMediaSource`. Release each activate and `CoTaskMemFree` the array. — [MS Learn: Audio/Video Capture in MF](https://learn.microsoft.com/en-us/windows/win32/medfound/audio-video-capture-in-media-foundation)
- `MF_DEVSOURCE_ATTRIBUTE_FRIENDLY_NAME` is a display name (may not be unique). `MF_DEVSOURCE_ATTRIBUTE_SOURCE_TYPE_VIDCAP_SYMBOLIC_LINK` uniquely identifies the device, which suits persisting the chosen camera. Reopen by symbolic link with `MFCreateDeviceSource`. — [MS Learn](https://learn.microsoft.com/en-us/windows/win32/medfound/audio-video-capture-in-media-foundation)
- Video capture devices are supported through the UVC class driver (UVC 1.1). The Source Reader is the recommended way to get frames. — [MS Learn](https://learn.microsoft.com/en-us/windows/win32/medfound/audio-video-capture-in-media-foundation)
- Shutdown: "you must shut down the device by calling Shutdown on the IMFMediaSource". Failure to call it can leak, because "the system may keep a reference to IMFMediaSource resources until Shutdown is called." — [MS Learn](https://learn.microsoft.com/en-us/windows/win32/medfound/audio-video-capture-in-media-foundation)
- `MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING` (UINT32, default 0) enables software YUV to RGB-32 conversion and deinterlacing. It is "not optimized for playback" and meant for small frame counts or non-real-time use. When it is TRUE, `MF_SOURCE_READER_D3D_MANAGER` and `MF_READWRITE_DISABLE_CONVERTERS` must be FALSE. Minimum Windows 7. — [MS Learn: MF_SOURCE_READER_ENABLE_VIDEO_PROCESSING](https://learn.microsoft.com/en-us/windows/win32/medfound/mf-source-reader-enable-video-processing)

### Inferences (implementation notes from general MF knowledge; verify against docs)
- Sequence: `MFStartup(MF_VERSION)`, then enumerate, then `ActivateObject`, then `MFCreateSourceReaderFromMediaSource(source, attrs, &reader)` with the video-processing attribute. Then `SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type)` where type has major Video, subtype RGB32 and, ideally, a native frame size of 640x480 or the lowest available. Then loop `ReadSample` and `ConvertToContiguousBuffer` + `Lock`. RGB32 is BGRA bottom-up or top-down depending on stride sign; check `MF_MT_DEFAULT_STRIDE`.
- Alternatively, `MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING` uses the hardware-capable video processor MFT. Either is fine at 5-10 fps.
- Rate control: cameras usually deliver 30 fps. Pick a native media type with the lowest frame rate (`MF_MT_FRAME_RATE`) or just drop frames, processing every 3rd-6th. Synchronous `ReadSample` on a dedicated `std::jthread` is simplest. The async mode (`MF_SOURCE_READER_ASYNC_CALLBACK` with `IMFSourceReaderCallback`) avoids a blocked thread but needs COM callback plumbing. Call `CoInitializeEx(COINIT_MULTITHREADED)` on the capture thread.
- Release: stop the read loop, `reader.Reset()`, `source->Shutdown()`, release the source. The LED should go off within about a second. Also release on session lock, sleep (`WM_POWERBROADCAST`), when focus mode is off, and when Windows camera privacy is denied (activation then fails with access denied; surface that to the user).
- Device loss: `ReadSample` returns `MF_SOURCE_READERF_ERROR` or `MF_SOURCE_READERF_ENDOFSTREAM` flags when the camera is unplugged or taken by another app. Treat that as CAMERA_UNAVAILABLE, back off, and re-enumerate, mirroring the audio device-reconnect pattern already in the app.
- Packaged (MSIX) builds need the `webcam` device capability in the manifest. Unpackaged desktop apps are governed by the "Let desktop apps access your camera" privacy toggle.

### Gaps
- MS Learn source-reader attribute overview page failed to load (connection refused). Details on `MF_SOURCE_READER_ENABLE_ADVANCED_VIDEO_PROCESSING` and async callback attributes are from general knowledge, not fetched this session.
- No source confirms how fast the LED turns off after `Shutdown()`. It is driver-dependent.

## 5. Privacy conventions

### Takeaway
Windows hardware guidance ties the camera LED to sensor activity at the hardware level, so the app cannot (and should not try to) hide capture. Good practice is explicit opt-in, an in-app "camera on" indicator, processing frames only in memory, storing only numeric calibration features, and a one-click off that actually releases the device.

### Cited Findings
- Microsoft's camera privacy guidance requires a visible LED that is on whenever the camera captures sensor data, with LED/privacy controls working at the hardware level rather than in software. — [MS Learn: Camera privacy controls](https://learn.microsoft.com/windows-hardware/drivers/stream/camera-privacy-controls); [MS Q&A on WHCP privacy LED guidance](https://docs.microsoft.com/answers/questions/608558/whcphlk-2202new-camera-hardware-privacy-shutter-in.html)
- Windows 11 has an optional on-screen camera privacy indicator (enabled through a registry value, `NoPhysicalCameraLED`). Settings > Privacy & security > Camera > Recent activity shows which apps used the camera. — [The Windows Club](https://www.thewindowsclub.com/how-to-enable-hidden-camera-privacy-indicator); [Neowin](https://www.neowin.net/guides/windows-11-has-a-hidden-camera-privacy-indicator-here-is-how-to-enable-it)
- Anecdotal: presence-sensing hardware can use the camera without lighting the LED, depending on implementation (user forum, low reliability). — [HP community](https://h30434.www3.hp.com/t5/Notebook-Operating-System-and-Recovery/Very-serious-security-problem/m-p/9447071)

### Inferences
- Conventions to adopt: off by default, with an explicit opt-in screen that says what is computed (face position and angles) and what is never stored (images). Show a persistent in-app or tray "camera active" badge while capturing. Keep frames in a reused in-memory buffer that is overwritten each frame and never written to disk or logs. Encrypt the calibration features with the app's existing at-rest encryption (th_db). Provide a "pause camera" hotkey. Auto-release on lock/sleep. The netguard posture (no network) already covers exfiltration.
- If a debug preview is offered, render it only while the settings page is open, and never record it.

### Gaps
- No authoritative source was fetched on standard UX conventions for third-party desktop camera apps beyond the hardware LED and OS indicator.
