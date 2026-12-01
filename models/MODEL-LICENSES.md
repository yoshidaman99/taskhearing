# Small models shipped with the program

These three run on this computer only. They are installed with every TaskHearing installer
(Setup and Update), next to the program in `models\speaker` and `models\vision`.

| File | What it does | Source | Licence |
|---|---|---|---|
| `speaker\wespeaker_en_voxceleb_resnet34_LM.onnx` | Voice recognition: tells who is speaking on "Them" lines (Settings > People) | WeSpeaker ResNet34-LM trained on VoxCeleb, ONNX from the sherpa-onnx `speaker-recongition-models` release: https://github.com/k2-fsa/sherpa-onnx/releases/tag/speaker-recongition-models | Weights: Creative Commons Attribution 4.0 (CC BY 4.0), WeSpeaker authors, https://github.com/wenet-e2e/wespeaker/blob/master/docs/pretrained.md. Code: Apache-2.0. Not modified. |
| `vision\face_detection_yunet_2023mar.onnx` | Focus guard: finds your face in the camera picture | OpenCV Zoo YuNet: https://github.com/opencv/opencv_zoo/tree/main/models/face_detection_yunet | MIT, Shiqi Yu and the OpenCV Zoo contributors. Not modified. |
| `vision\face_landmarks.onnx` | Focus guard: eye, iris and head landmarks (478 points) | ONNX conversion of MediaPipe Face Mesh V2: https://huggingface.co/fernandotonon/QtMeshEditor-facemesh-onnx (original: https://developers.google.com/edge/mediapipe/solutions/vision/face_landmarker) | Apache-2.0, Google LLC (MediaPipe). Not modified. |

Voiceprints made with the voice model are 256 numbers per person, kept in the encrypted database;
sound is never kept for them. Camera pictures are looked at once in memory and dropped; they are
never saved or sent.
