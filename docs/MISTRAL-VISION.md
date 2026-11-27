# Cloud vision analysis with a hosted Mistral model

Open **View → Cloud vision analysis…**. The window sends one linked optical
display preview to a Mistral vision model together with a plain-language target
("ships in the harbour", "radars or antennas", "trenches") and returns a written
answer plus, when the model localizes them, boxes that can be recorded as
ordinary unreviewed observations.

This is a hosted, opt-in request. Nothing is uploaded until the analyst presses
**Analyze preview**, and the application never sends imagery in the background.

## Requirements

- A Mistral API key. Save it once with **Save key**; it is stored in the
  operating-system credential store (macOS Keychain, Linux Secret Service) under
  the account `mistral`. There is no plaintext fallback and no profile copy.
- Network access. The window is unavailable when Helios runs with `--offline`.
- A saved mission with a linked optical product. Cloud analysis reads the same
  linked evidence as local assistance; it does not create evidence.

## Workflow

1. Link imported optical evidence to the selected mission in Mission Control.
2. Open **Cloud vision analysis…** and choose the linked acquisition.
3. Pick a model and describe the target. The description is free text and may
   name ships, docks, cranes, radars, antennas, trenches or anything else.
4. Press **Analyze preview**. The preview is downscaled to at most 1568 pixels
   on its long side and re-encoded as JPEG before it leaves the computer.
5. Review the written answer and each box against the uploaded preview and the
   source image.
6. Select detections and **Add as an unreviewed observation**. The normal
   observation review still records your own decision and rationale separately.

The answer text is always shown, even when the model refuses to return the
requested boxes, so an unusable JSON response never discards the analysis.

## What is recorded

An accepted detection is an ordinary mission observation with explicit
provenance:

| Field | Meaning |
| --- | --- |
| `modelBackend` | `mistral-vision`, distinct from the local ONNX backends. |
| `modelName` | The exact model identifier requested. |
| `modelContractSHA256` | SHA256 of the JSON request body, including the question. |
| `inputSHA256` | SHA256 of the source preview file on disk. |
| `responseSHA256` | SHA256 of the retained provider response. |
| `imageBox`, `imagePixelBox` | Normalized and pixel boxes over the uploaded preview. |
| `bounds`, `coordinate` | Geographic box and centre inside the evidence footprint. |
| `modelScore` | Present only when the model reported a confidence. |

A hosted model has no downloadable artifact to hash, so the recorded provenance
is the request contract, the uploaded preview and the response — not a model
file hash. Observations are validated against that contract in
`Missions::validateModelProvenance`; an incomplete or malformed record is
rejected instead of being shown as evidence.

## Limits

- The upload is a bounded display preview. Downscaling and JPEG encoding lose
  detail; a preview never adds information to the sensor's original pixels.
- Boxes are the model's own estimate. They are not image registration, a
  detector score or a measured footprint, and `modelScore` is not a calibrated
  probability.
- Answers can be wrong, incomplete or plausible but ungrounded. Every claim
  still requires analyst review against the source and, where possible, a
  second dated acquisition.
- Provider availability, model names, quotas, latency and pricing are outside
  this project's control. Failures are reported with the HTTP status; the key is
  never placed in a URL, log or error message.
- Transparent or no-data previews, oversized previews and dateline-crossing
  footprints are rejected before a request is built.
- Uploaded imagery leaves this computer. Assess whether the source licence and
  your own handling rules permit sending a given acquisition to a third-party
  inference service. Helios does not decide that for you and does not upload
  anything without the explicit **Analyze preview** action.

## Failure messages

| Symptom | Meaning |
| --- | --- |
| "The Mistral API key was rejected" | HTTP 401/403: the saved key is wrong, revoked or for another account. |
| "rate limited or out of quota" | HTTP 429: wait, or review the account plan. |
| "rejected the analysis request" | HTTP 400/422: unknown model identifier or unsupported parameters. |
| "did not return a readable chat-completions response" | The response envelope was not a chat completion. |
| "exceeded its configured byte limit" | The response was larger than the bounded 2 MiB read. |

## Relation to local assistance

Local assistance ([LOCAL-INFERENCE.md](LOCAL-INFERENCE.md)) runs an owned ONNX
model on the CPU with no upload. Cloud vision analysis is the opposite trade: no
local model, but the preview leaves the machine. Both write the same
unreviewed-observation records, so mission review, timelines and exports do not
need to know which one produced a proposal.
