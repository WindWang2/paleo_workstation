**用户**：find my seismic section view and describe what it shows

1. 模型 → `paleo.seismic_view_list` {}
   ⇐ ok=True code=ok status=None contract=paleo.seismic-display.v1
      view_ref="sv-67036805e0324051aee96232" state=ready generation=1 agent_overrides=0
      total_count=1
2. 模型 → `paleo.seismic_view_get` {"view_ref": "sv-67036805e0324051aee96232"}
   ⇐ ok=True code=ok status=None contract=paleo.seismic-display.v1
      view: state=ready displayed=inline/1007 traces=4 samples=64 twt=[100,226] overrides={"count": 0, "fields": []}
      color_map=red_white_blue contrast=1.45 gain=1 polarity=False viewport=(zoom_x 191, zoom_y 7.35938, vExag 1)
   模型：state=ready line=1007 cm=red_white_blue gain=1 overrides=0

**用户**：show inline 1012 from the candidate list

1. 模型 → `paleo.seismic_view_get` {"axis": "inline", "view_ref": "sv-67036805e0324051aee96232"}
   ⇐ ok=True code=ok status=None contract=paleo.seismic-display.v1
      axis=inline values=[1000, 1003, 1007, 1012, 1018] total=5 has_more=False
2. 模型 → `paleo.seismic_view_select_slice` {"axis": "inline", "line_number": 1012, "state_token": "3b8410679c68d69f52df09a5021073f5", "view_ref": "sv-67036805e0324051aee96232"}
   ⇐ ok=True code=ok status=ready contract=paleo.seismic-display.v1
      displayed=inline/1012 traces=4 samples=64
3. 模型 → `paleo.seismic_view_get` {"view_ref": "sv-67036805e0324051aee96232"}
   ⇐ ok=True code=ok status=None contract=paleo.seismic-display.v1
      view: state=ready displayed=inline/1012 traces=4 samples=64 twt=[100,226] overrides={"count": 0, "fields": []}
      color_map=red_white_blue contrast=1.45 gain=1 polarity=False viewport=(zoom_x 214, zoom_y 8.59375, vExag 1)
   模型：state=ready line=1012 cm=red_white_blue gain=1 overrides=0

**用户**：grayscale at contrast 1.5, gain 2 with reversed polarity, fit at 2x vertical

1. 模型 → `paleo.seismic_view_get` {"view_ref": "sv-67036805e0324051aee96232"}
   ⇐ ok=True code=ok status=None contract=paleo.seismic-display.v1
      view: state=ready displayed=inline/1012 traces=4 samples=64 twt=[100,226] overrides={"count": 0, "fields": []}
      color_map=red_white_blue contrast=1.45 gain=1 polarity=False viewport=(zoom_x 214, zoom_y 8.59375, vExag 1)
2. 模型 → `paleo.seismic_view_set_render` {"color_map": "grayscale", "content_ref": "sc-9a7d046401c64065b9cb2fd8", "contrast": 1.5, "state_token": "cd086ae4f305a2a62415057c11d16546", "view_ref": "sv-67036805e0324051aee96232"}
   ⇐ ok=True code=ok status=applied contract=paleo.seismic-display.v1
      status="applied"
      changed=["color_map", "contrast"]
3. 模型 → `paleo.seismic_view_set_gain` {"content_ref": "sc-9a7d046401c64065b9cb2fd8", "gain": 2, "polarity": true, "state_token": "2ad71041114dd074b7b372d6ca6a87a2", "view_ref": "sv-67036805e0324051aee96232"}
   ⇐ ok=True code=ok status=applied contract=paleo.seismic-display.v1
      status="applied"
      changed=["gain", "polarity"]
4. 模型 → `paleo.seismic_view_set_viewport` {"content_ref": "sc-9a7d046401c64065b9cb2fd8", "mode": "fit", "state_token": "59e19c4cc8b125bb32eb337fd1f4585b", "vertical_exaggeration": 2, "view_ref": "sv-67036805e0324051aee96232"}
   ⇐ ok=True code=ok status=applied contract=paleo.seismic-display.v1
      status="applied"
      clamped=false
      clamp_reason=""
      actual=(trace [0,4] twt [100,164] zoom_x 214 zoom_y 17.1875 vExag 2)
5. 模型 → `paleo.seismic_view_get` {"view_ref": "sv-67036805e0324051aee96232"}
   ⇐ ok=True code=ok status=None contract=paleo.seismic-display.v1
      view: state=ready displayed=inline/1012 traces=4 samples=64 twt=[100,226] overrides={"count": 5, "fields": ["color_map", "contrast", "gain", "polarity", "viewport"]}
      color_map=grayscale contrast=1.5 gain=2 polarity=True viewport=(zoom_x 214, zoom_y 17.1875, vExag 2)
   模型：state=ready line=1012 cm=grayscale gain=2 overrides=5

**用户**：the user changed the gain; clear your display overrides

1. 模型 → `paleo.seismic_view_get` {"view_ref": "sv-67036805e0324051aee96232"}
   ⇐ ok=True code=ok status=None contract=paleo.seismic-display.v1
      view: state=ready displayed=inline/1012 traces=4 samples=64 twt=[100,226] overrides={"count": 4, "fields": ["color_map", "contrast", "polarity", "viewport"]}
      color_map=grayscale contrast=1.5 gain=2.5 polarity=True viewport=(zoom_x 214, zoom_y 17.1875, vExag 2)
2. 模型 → `paleo.seismic_view_clear_overrides` {"content_ref": "sc-9a7d046401c64065b9cb2fd8", "state_token": "07825d5702390f2b09def699b778b29b", "view_ref": "sv-67036805e0324051aee96232"}
   ⇐ ok=True code=ok status=cleared contract=paleo.seismic-display.v1
      status="cleared"
      taken_over=["gain"]
      restored=["color_map", "contrast", "polarity", "viewport"]
3. 模型 → `paleo.seismic_view_get` {"view_ref": "sv-67036805e0324051aee96232"}
   ⇐ ok=True code=ok status=None contract=paleo.seismic-display.v1
      view: state=ready displayed=inline/1012 traces=4 samples=64 twt=[100,226] overrides={"count": 0, "fields": []}
      color_map=red_white_blue contrast=1.45 gain=2.5 polarity=False viewport=(zoom_x 214, zoom_y 8.59375, vExag 1)
   模型：state=ready line=1012 cm=red_white_blue gain=2.5 overrides=0

**用户**：read that view again

1. 模型 → `paleo.seismic_view_get` {"view_ref": "sv-67036805e0324051aee96232"}
   ⇐ ok=False code=invalid_view_ref status=None contract=paleo.seismic-display.v1
      payload={"code": "invalid_view_ref", "contract": "paleo.seismic-display.v1", "field": "view_ref", "ok": false}
2. 模型 → `paleo.seismic_view_list` {}
   ⇐ ok=True code=ok status=None contract=paleo.seismic-display.v1
      view_ref="sv-669f0c7625594adeb5381997" state=ready generation=1 agent_overrides=0
      total_count=1
