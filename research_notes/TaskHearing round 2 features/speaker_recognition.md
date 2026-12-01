# On-device speaker recognition for the "Them" stream (offline, ONNX Runtime CPU/DirectML)

Research date: 2026-11-26. All model facts are from primary sources (GitHub API on the sherpa-onnx release, sherpa-onnx C++ source, WeSpeaker/3D-Speaker READMEs, TitaNet paper). Product UX facts are from vendor help pages where they could be fetched; Otter's own help centre returned HTTP 403, so Otter notes are weaker.

## Q1. Best small ONNX speaker-embedding models (size, licence, input, dim, EER, speed)

### Takeaway
The best small English choices are WeSpeaker ResNet34-LM (26.5 MB, 256-dim, Vox1-O EER 0.797%) and CAM++ (about 29 MB, 7.18M params, Vox1-O EER 0.65-0.80%); both take 16 kHz mono, 80-dim Kaldi fbank with per-utterance mean subtraction, and both are Apache-2.0 code with CC BY 4.0 (VoxCeleb-derived) weights. TitaNet-small (40 MB, 192-dim, EER 1.15%) and ECAPA-TDNN-512 (192-dim, EER 1.069%) are slightly less accurate at similar size.

### Cited Findings
**Comparison table (sizes are the exact sherpa-onnx ONNX file sizes from the GitHub release API)**

| Model (sherpa-onnx file) | ONNX bytes | Params | Embedding dim | Vox1-O EER (clean) | Vox1-E / Vox1-H EER |
|---|---|---|---|---|---|
| wespeaker_en_voxceleb_resnet34.onnx | 26,534,365 | 6.63M | 256 | 0.867% | 1.049% / 1.959% |
| wespeaker_en_voxceleb_resnet34_LM.onnx | 26,530,550 | 6.63M | 256 | 0.797% (0.659% with AS-Norm+QMF) | 0.937% / 1.695% |
| wespeaker_en_voxceleb_CAM++.onnx | 29,281,636 | 7.18M | not stated in WeSpeaker README (3D-Speaker CAM++ is 192, see Gaps) | 0.803% | 0.932% / 1.860% |
| wespeaker_en_voxceleb_CAM++_LM.onnx | 29,281,639 | 7.18M | as above | 0.659% (LM + AS-Norm) | 0.803% / 1.569% (LM + AS-Norm) |
| 3dspeaker_speech_campplus_sv_en_voxceleb_16k.onnx | 29,596,979 | 7.18M | see Gaps | 0.73% (CAM++), 0.65% (CAM++-lm) | not reported |
| 3dspeaker_speech_campplus_sv_zh_en_16k-common_advanced.onnx | 28,281,165 | - | - | not found | - |
| 3dspeaker_speech_eres2net_sv_en_voxceleb_16k.onnx | 26,485,264 | - | - | not found in fetched pages | - |
| nemo_en_titanet_small.onnx | 40,257,283 | 6.4M | 192 | 1.15% (VoxCeleb1 cleaned, cosine) | - |
| nemo_en_titanet_large.onnx | 101,405,493 | 25.3M | 192 | 0.68% | - |
| ECAPA_TDNN_GLOB_c512 (WeSpeaker; not in sherpa release) | n/a | 6.19M | 192 | 1.069% (0.782% LM+AS-Norm) | 1.209% / 2.310% |
| ResNet221_LM / ResNet293_LM (larger) | 95.0 MB / 114.3 MB | 23.79M / 28.62M | 256 | 0.505% / 0.425% (best settings) | 0.676/1.213 ; 0.641/1.146 |

- WeSpeaker VoxCeleb table (params, emb dims, EERs above) and training setup "fbank80, num_frms200 ... ArcMargin"; scoring uses cosine with mean subtraction (vox2_dev mean) plus optional AS-Norm and QMF — [WeSpeaker voxceleb v2 README](https://raw.githubusercontent.com/wenet-e2e/wespeaker/master/examples/voxceleb/v2/README.md)
- WeSpeaker says "LM" models are further fine-tuned with large-margin fine-tuning and can perform better on audio longer than 3 seconds; VoxCeleb-trained models follow the dataset licence, Creative Commons Attribution 4.0 International — [WeSpeaker pretrained.md](https://raw.githubusercontent.com/wenet-e2e/wespeaker/master/docs/pretrained.md)
- 3D-Speaker CAM++ on VoxCeleb: 7.18M params, Vox1-O EER 0.73% (MinDCF 0.091), CAM++-lm 0.65% (0.086); features "80-dim fbank, mean normalization, speed perturb" — [3D-Speaker sv-cam++ README](https://raw.githubusercontent.com/modelscope/3D-Speaker/main/egs/voxceleb/sv-cam++/README.md)
- TitaNet-S 6.4M params EER 1.15%, TitaNet-M 13.4M 0.81%, TitaNet-L 25.3M 0.68% on VoxCeleb1 cleaned trials with cosine backend; inputs are 80-dim mel spectrograms, 512 FFT, Hann window, 25 ms frames / 10 ms shift — [TitaNet paper, arXiv 2110.04410](https://ar5iv.labs.arxiv.org/html/2110.04410)
- TitaNet embeddings are 192-dim, 16 kHz mono input; model is under the NeMo toolkit licence — [NGC titanet_small](https://catalog.ngc.nvidia.com/orgs/nvidia/teams/nemo/models/titanet_small)
- Repo licences (GitHub API): 3D-Speaker, WeSpeaker, sherpa-onnx, SpeechBrain, NVIDIA NeMo are all Apache-2.0 — [GitHub API: modelscope/3D-Speaker](https://github.com/modelscope/3D-Speaker), [wenet-e2e/wespeaker](https://github.com/wenet-e2e/wespeaker), [k2-fsa/sherpa-onnx](https://github.com/k2-fsa/sherpa-onnx), [speechbrain/speechbrain](https://github.com/speechbrain/speechbrain), [NVIDIA/NeMo](https://github.com/NVIDIA/NeMo)

### Inferences
- For a ~26-30 MB budget, WeSpeaker ResNet34-LM or CAM++(-LM) is the sweet spot: about 0.65-0.8% EER on clean VoxCeleb, roughly 30% fewer errors than TitaNet-small at a smaller file size. The weights are CC BY 4.0, so commercial use should be fine with attribution in the About/licences screen (still worth a legal check).
- A ~7M-param model on 1.5-3 s of audio is a light CPU load; DirectML is probably unnecessary and may cost more in transfer overhead than it saves. This is my estimate. I found no measured RTF (see Gaps).
- All of these are trained on VoxCeleb (interview speech). Codec-compressed meeting audio (Teams/Zoom/Meet loopback) is a domain shift, so expect real-world EER well above the paper numbers. Tune thresholds on the user's own data.

### Gaps
- I found no published CPU real-time factor for these exact ONNX files. Benchmark locally (sherpa-onnx ships `speaker-embedding-extractor` tests).
- The WeSpeaker README does not state the CAM++ embedding dimension, and the fetched 3D-Speaker README does not either. The CAM++ paper/config uses 192 (embedding_size=192), but I did not verify it from a fetched page. Read the ONNX output shape or sherpa `Dim()` at load time and do not hard-code it.
- No EER found for 3D-Speaker `eres2net_sv_en_voxceleb_16k` or `campplus_sv_zh_en_16k-common_advanced` (the latter is trained on a large zh/en "common" corpus and may generalise better to non-VoxCeleb audio, but this is untested).
- The 3D-Speaker ModelScope model-card licence was not fetched (the repo is Apache-2.0).

## Q2. Exact sherpa-onnx download URLs and feature extraction

### Takeaway
English-capable models are at `https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/<file>` (tag spelled "recongition"). For WeSpeaker/3D-Speaker models, sherpa-onnx computes 80-dim kaldi-native-fbank (16 kHz, 25/10 ms, povey window, dither 0, snip_edges false) plus per-utterance mean subtraction. NeMo models use librosa-style mel with per-feature mean and variance normalisation.

### Cited Findings
- The release tag `speaker-recongition-models` contains 38 assets, including test WAVs and `checksum.txt`; the docs say pre-trained models are at that tag (spelling as written) — [sherpa-onnx speaker identification docs](https://k2-fsa.github.io/sherpa/onnx/speaker-identification/index.html); asset list via [GitHub releases API](https://github.com/k2-fsa/sherpa-onnx/releases/tag/speaker-recongition-models)
- English-capable download URLs (verified browser_download_url from the GitHub API):
  - https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/wespeaker_en_voxceleb_resnet34.onnx
  - https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/wespeaker_en_voxceleb_resnet34_LM.onnx
  - https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/wespeaker_en_voxceleb_CAM%2B%2B.onnx
  - https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/wespeaker_en_voxceleb_CAM%2B%2B_LM.onnx
  - https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/wespeaker_en_voxceleb_resnet152_LM.onnx (79.2 MB)
  - https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/wespeaker_en_voxceleb_resnet221_LM.onnx (95.0 MB)
  - https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/wespeaker_en_voxceleb_resnet293_LM.onnx (114.3 MB)
  - https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/3dspeaker_speech_campplus_sv_en_voxceleb_16k.onnx
  - https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/3dspeaker_speech_campplus_sv_zh_en_16k-common_advanced.onnx
  - https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/3dspeaker_speech_eres2net_sv_en_voxceleb_16k.onnx
  - https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/nemo_en_titanet_small.onnx
  - https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/nemo_en_titanet_large.onnx
  - https://github.com/k2-fsa/sherpa-onnx/releases/download/speaker-recongition-models/nemo_en_speakerverification_speakernet.onnx (23.4 MB)
  - Note: `+` in the CAM++ filenames must be URL-encoded as `%2B`.
- Also in the release (Chinese-only, skip for English): wespeaker_zh_cnceleb_resnet34(_LM), 3dspeaker campplus zh-cn common, eres2net/eres2netv2 zh-cn variants (up to 220 MB) — [GitHub releases API](https://github.com/k2-fsa/sherpa-onnx/releases/tag/speaker-recongition-models)
- General (WeSpeaker/3D-Speaker) extractor: sets only `sampling_rate` and `normalize_samples` from ONNX metadata; if metadata `feature_normalize_type == "global-mean"` it subtracts the per-dimension mean over the frames of the current input (`m.rowwise() - m.colwise().mean()`). This is mean subtraction only, with no variance normalisation — [speaker-embedding-extractor-general-impl.h](https://raw.githubusercontent.com/k2-fsa/sherpa-onnx/master/sherpa-onnx/csrc/speaker-embedding-extractor-general-impl.h)
- FeatureExtractorConfig defaults that therefore apply to WeSpeaker/3D-Speaker: sampling_rate 16000, feature_dim 80, low_freq 20, high_freq -400, dither 0, normalize_samples true, snip_edges false, frame_shift 10 ms, frame_length 25 ms, remove_dc_offset true, preemph 0.97, window "povey", round_to_power_of_two true — [features.h](https://raw.githubusercontent.com/k2-fsa/sherpa-onnx/master/sherpa-onnx/csrc/features.h)
- NeMo extractor: feature_dim, window_type, frame shift/length from metadata; normalize_samples true, snip_edges true, low_freq 0, is_librosa true, remove_dc_offset false; `feature_normalize_type == "per_feature"` applies per-feature mean and variance normalisation — [speaker-embedding-extractor-nemo-impl.h](https://raw.githubusercontent.com/k2-fsa/sherpa-onnx/master/sherpa-onnx/csrc/speaker-embedding-extractor-nemo-impl.h)

### Inferences
- If TaskHearing calls ONNX Runtime directly (not through sherpa-onnx), it must reproduce kaldi fbank exactly (povey window, preemph 0.97, DC removal, 512-pt FFT, 80 mel bins 20 Hz to Nyquist-400 Hz, log energies) and then subtract the mean over the segment. Simpler: link kaldi-native-fbank (Apache-2.0, header-light C++) or sherpa-onnx's C API, which already wraps ORT and ships `SpeakerEmbeddingExtractor` and `SpeakerEmbeddingManager`.
- Read `sample_rate`, `normalize_samples` and `feature_normalize_type` from the ONNX custom metadata at load time, as sherpa does, so models can be swapped.
- "normalize_samples true" means the waveform is in float [-1, 1]; false means int16-scale values. A mismatch silently ruins embeddings.

### Gaps
- I did not confirm sherpa-onnx's ORT DirectML provider support for these models. sherpa-onnx's `provider` option is generic. The app already bundles ORT+DML and can load the ONNX directly.

## Q3. Thresholds, enrolment, unknown speakers

### Takeaway
sherpa-onnx's reference speaker-ID uses cosine similarity on L2-normalised embeddings with a default threshold of 0.6, and enrols by averaging several clips' embeddings into one centroid. Published diarization systems tune cosine thresholds per dataset (around 0.5-0.62), so TaskHearing should calibrate on its own loopback audio and keep a "Speaker N" fallback with online clustering.

### Cited Findings
- `speaker-identification.py` enrols each speaker from multiple files, averages the embeddings (`ans / len(filenames)`), registers with `manager.add(name, embedding)`, and matches with `manager.search(embedding, threshold=...)`, default `--threshold 0.6`, returning "unknown" below threshold — [sherpa-onnx speaker-identification.py](https://raw.githubusercontent.com/k2-fsa/sherpa-onnx/master/python-api-examples/speaker-identification.py)
- SpeakerEmbeddingManager: multi-embedding Add sums the raw vectors and L2-normalises the result (a centroid direction). Search normalises the query and takes the dot product with every stored row (cosine), returning the best name only if max_score >= threshold. Verify/Score do the same against one name. Note that Search/Verify normalise the caller's buffer in place — [speaker-embedding-manager.cc](https://raw.githubusercontent.com/k2-fsa/sherpa-onnx/master/sherpa-onnx/csrc/speaker-embedding-manager.cc)
- sherpa-onnx offline diarization example: pyannote segmentation-3.0 + speaker embedding + FastClustering with `cluster_threshold` default 0.5 (used only when num_speakers is -1; "smaller cluster_threshold leads to more clusters"), min_duration_on 0.3 s, min_duration_off 0.5 s — [offline-speaker-diarization.py](https://raw.githubusercontent.com/k2-fsa/sherpa-onnx/master/python-api-examples/offline-speaker-diarization.py)
- Example tuned diarization thresholds (DKU VoxSRC 2021): segment threshold 0.54, stop threshold 0.62, 6 s cut-off between long and short clusters, all grid-searched on a dev set — [DKU-DukeECE-Lenovo VoxSRC-21](https://arxiv.org/pdf/2109.02002); VoxSRC-22 system used stop threshold 0.6 — [DKU-DukeECE VoxSRC-22](https://arxiv.org/pdf/2210.01677)
- WeSpeaker LM models are tuned for, and perform better on, audio longer than 3 s — [WeSpeaker pretrained.md](https://raw.githubusercontent.com/wenet-e2e/wespeaker/master/docs/pretrained.md)
- WeSpeaker's best numbers use cosine plus mean subtraction (a cohort mean) plus AS-Norm — [WeSpeaker voxceleb v2 README](https://raw.githubusercontent.com/wenet-e2e/wespeaker/master/examples/voxceleb/v2/README.md)

### Inferences (design suggestions, not sourced facts)
- Matching: L2-normalise everything and use cosine. Start with accept >= 0.6 (sherpa default), and use a grey zone of roughly 0.45-0.6 as "probably X?" or wait for more audio. Calibrate per model, because CAM++, ResNet and TitaNet score distributions differ.
- Enrolment: keep every labelled sample embedding per person, plus a centroid. Score = max(centroid cosine, top-k mean of per-sample cosines). This is more robust than the centroid alone when a person's audio varies (headset vs laptop mic). Cap the stored samples (e.g. 20 to 50 per person), drop the oldest or least consistent ones, and only add a sample automatically when its match is high-confidence (for example >= 0.7) to avoid drift.
- Segment length: skip segments under about 1 s, treat 1-1.5 s as low confidence, and prefer >= 2-3 s windows. Accumulate VAD speech per ASR turn before embedding. LM models are explicitly tuned for > 3 s.
- Unknown speakers: run online (leader-follower) clustering of unmatched segment embeddings within a meeting. Assign to the nearest "Speaker N" cluster if cosine >= ~0.5, otherwise open a new cluster. Update the cluster centroid as a running mean. When the user names "Speaker 2", promote that cluster's embeddings into a persistent profile. Optionally re-cluster offline at the end of the meeting (sherpa offline diarization) to fix early errors.
- Overlap and crosstalk on the loopback stream will produce mixed embeddings. Reject segments whose best two clusters score close together (low margin).
- Store voiceprints encrypted with the existing th_db encryption. They are biometric data.

### Gaps
- I found no authoritative per-model "same speaker" cosine distribution for these exact ONNX models on meeting/VoIP audio, and no study of EER against segment duration for these models. Calibrate locally.
- The exact semantics of sherpa FastClustering's threshold (distance vs similarity) are inferred from the docstring only.

## Q4. How Otter, Fireflies, Granola and Teams name speakers and keep names

### Takeaway
Teams is the only one with a documented, consented voice profile: explicit opt-in enrolment, named attribution for enrolled people, "Speaker N" for everyone else, and deletion on opt-out. Otter learns a voice once you tag a speaker and reuses it in later meetings. Fireflies and Granola rely on manual renaming or meeting-platform display names rather than voiceprints.

### Cited Findings
- Teams: users opt in under Recognition settings in the Teams desktop app. Teams builds the voice profile from the next eligible meetings (typically a couple of meetings), or the user can enrol manually. Admins can turn the feature on or off. Users can delete their voice/face profile at any time. Consent is required, unenrolling deletes the data, and Microsoft says the profiles aren't used to train models — [Microsoft Support: Create your Teams recognition profile](https://support.microsoft.com/da-DK/teams/calls-devices/create-your-microsoft-teams-recognition-profile); [Microsoft Learn: voice and face recognition](https://learn.microsoft.com/microsoftteams/rooms/voice-and-face-recognition)
- Teams Rooms policy `roomAttributeUserOverride`: Off (no attribution), Attribute (enrolled users shown by name, non-enrolled shown as "Speaker"), Distinguish (speaker 1, speaker 2... with no names regardless of enrolment). Only invitees with voice profiles are candidates (limit 50 invitees, and at most 10 in-room attendees recommended). Voice signature is "stored securely in your organization's tenant"; profile setup "in seconds" from the desktop app — [Microsoft Learn: voice recognition in Teams Rooms](https://learn.microsoft.com/microsoftteams/rooms/voice-recognition)
- Teams restricts candidates to the meeting invite list ("Speaker attribution using the meeting invite list") — [Microsoft Learn: voice recognition](https://learn.microsoft.com/microsoftteams/rooms/voice-recognition)
- Granola: default labels are "Me" (mic) and "Them" (system audio). Optional speaker tags use display names and active-speaker info from Google Meet/Zoom/Teams via Accessibility access or the Meet extension. Users correct names by editing notes or asking Granola Chat. There is no voice-based identification, it can't separate people sharing one room device, and tags don't apply to older transcripts — [Granola speaker attribution](https://docs.granola.ai/help-center/taking-notes/speaker-attribution.md)
- Fireflies: rename a speaker in Notepad, choosing "Apply to current speaker (only that instance)" or "Apply to all 'Speaker X' (across the whole transcript)". Users can split paragraphs and regenerate summaries so action items go to the right people. Only the meeting owner can edit. Uploaded files get "Speaker 1/2/3" labels — [Fireflies: change speaker names](https://guide.fireflies.ai/hc/en-us/articles/360020248198-How-to-Change-the-Names-of-Speakers); [Fireflies: edit labels in uploaded files](https://guide.fireflies.ai/articles/1234873612-how-to-edit-speaker-labels-in-uploaded-files)
- Otter (secondary sources): "teach Otter their voice by identifying them in the conversation", after which Otter lists recent speakers to choose from — [Otter Starter Guide via aitopics](https://aitopics.org/doc/news:1F803412). TechCrunch described Otter's voice print as the voice equivalent of facial recognition, used to identify the speaker going forward — [TechCrunch 2018](https://techcrunch.com/2018/02/26/otters-new-app-lets-you-record-transcribe-search-and-share-your-voice-conversations). Otter faces a class action alleging it secretly captured conversations — [Fast Company](https://www.fastcompany.com/91633159/w_32)

### Inferences (UX conventions to copy)
- Default to anonymous "Speaker 1/2" per meeting. Let the user click a label to name it, with Fireflies-style scope ("this line only" vs "all Speaker 2 in this meeting") plus a third option, "remember this voice for future meetings", which creates the persistent profile.
- Offer a picker of recent/known people (Otter convention) when naming, so one person isn't enrolled twice.
- Treat voiceprints as consented biometric data, following Teams: an explicit opt-in toggle for remembering voices, a per-person "forget voice" control that deletes stored embeddings, and no use for training. Because TaskHearing records other people (the "Them" stream), add a one-time notice that the user is responsible for telling participants. The Otter lawsuit shows the risk.
- Optional hint source, as Granola does: the meeting app's active-speaker display name (via UI Automation) could seed names, but that is a separate feature.

### Gaps
- Otter's official help centre (help.otter.ai) returned 403, so I could not confirm its current "speaker identification" settings, how voiceprint deletion works, or whether it is per-workspace.
- I found no Fireflies documentation of cross-meeting voice memory. The fetched pages imply manual, per-transcript naming.
- Teams' exact enrolment audio duration and inactivity retention period were not in the fetched pages.
