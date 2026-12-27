# Office Fixtures

Synthetic documents used by `tst_officepreview` to verify the native C++/Qt6
document reader and preview widget (`OfficeDocumentReader` / `OfficePreviewWidget`):
`sample.docx`, `sample.xlsx`, `sample.pptx`, and `sample.ppt`.
No web editor or external office runtime is required.

```bash
ctest --test-dir .build/win-dev -R '^tst_officepreview$' --output-on-failure
```
