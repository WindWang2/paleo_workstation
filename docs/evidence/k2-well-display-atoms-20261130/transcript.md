
**用户**：open the K2-MODEL curve view and describe its current display

1. 模型 → `paleo.query_project` {"topic":"wells"}
   ⇐ ok=True code=ok status=None contract=paleo.project.query.page.v1

2. 模型 → `paleo.query_project` {"topic":"well_details","well_id":"well-1"}
   ⇐ ok=True code=ok status=None contract=paleo.project.query.page.v1

3. 模型 → `paleo.open_curve_view` {"asset_id":"ast-1","version_id":"ver-1","well_id":"well-1"}
   ⇐ ok=True code=None status=ready contract=paleo.well-display.v1
      view_ref="wv-4f3d6dce48ad4e178b681a3e"
      generation=1
      page_open=true
      page_focused=true
      source_kind="model_raw"
      well_name="K2-MODEL"

4. 模型 → `paleo.well_view_get` {"view_ref":"wv-4f3d6dce48ad4e178b681a3e"}
   ⇐ ok=True code=None status=None contract=paleo.well-display.v1
      view: state=ready tracks=4 depth.data=[1000,1199.5] visible=[1000,1090.6197810943588] overrides={"count": 0, "depth_view": false}
      track tk-ab3a933835534b2686bac97f idx=1 w=150 agent_fields=[] curves=[('GR', 'cv-ded85be6a7584161aa6077b0', 50, 59, 'model')]
      track tk-87ffa000f14c4861a1ffedc5 idx=2 w=150 agent_fields=[] curves=[('RHOB', 'cv-52c8d8b706934f4ba7c74592', 52, 61, 'model')]
      track tk-f359f503983449dea467b245 idx=3 w=150 agent_fields=[] curves=[('NPHI', 'cv-ae8f3de62fc24740a95a6077', 54, 63, 'model')]

**用户**：narrow the GR track, set its scale to 10-150 and show 1050-1150 m

1. 模型 → `paleo.well_view_get` {"view_ref":"wv-4f3d6dce48ad4e178b681a3e"}
   ⇐ ok=True code=None status=None contract=paleo.well-display.v1
      view: state=ready tracks=4 depth.data=[1000,1199.5] visible=[1000,1090.6197810943588] overrides={"count": 0, "depth_view": false}
      track tk-ab3a933835534b2686bac97f idx=1 w=150 agent_fields=[] curves=[('GR', 'cv-ded85be6a7584161aa6077b0', 50, 59, 'model')]
      track tk-87ffa000f14c4861a1ffedc5 idx=2 w=150 agent_fields=[] curves=[('RHOB', 'cv-52c8d8b706934f4ba7c74592', 52, 61, 'model')]
      track tk-f359f503983449dea467b245 idx=3 w=150 agent_fields=[] curves=[('NPHI', 'cv-ae8f3de62fc24740a95a6077', 54, 63, 'model')]

2. 模型 → `paleo.well_view_set_tracks` {"state_token":"55856dbea54b8c5edf33a7afa8446f7d","tracks":[{"track_ref":"tk-ab3a933835534b2686bac97f","width":222}],"view_ref":"wv-4f3d6dce48ad4e178b681a3e"}
   ⇐ ok=True code=None status=applied contract=paleo.well-display.v1
      changed=["tk-ab3a933835534b2686bac97f.width"]

3. 模型 → `paleo.well_view_set_curve_display` {"curve_ref":"cv-ded85be6a7584161aa6077b0","scale_max":150,"scale_min":10,"state_token":"9804df3b4bb38b9cb452e7f4f20f4d78","track_ref":"tk-ab3a933835534b2686bac97f","view_ref":"wv-4f3d6dce48ad4e178b681a3e"}
   ⇐ ok=True code=None status=applied contract=paleo.well-display.v1
      changed=["scale_min","scale_max"]

4. 模型 → `paleo.well_view_set_depth_view` {"bottom":1150,"mode":"window","state_token":"0bdafd3b03d3957d09d6ea33b636b484","top":1050,"view_ref":"wv-4f3d6dce48ad4e178b681a3e"}
   ⇐ ok=True code=None status=None contract=paleo.well-display.v1
      clamped=false

5. 模型 → `paleo.well_view_get` {"view_ref":"wv-4f3d6dce48ad4e178b681a3e"}
   ⇐ ok=True code=None status=None contract=paleo.well-display.v1
      view: state=ready tracks=4 depth.data=[1000,1199.5] visible=[1050,1150] overrides={"count": 4, "depth_view": true}
      track tk-ab3a933835534b2686bac97f idx=1 w=222 agent_fields=['width'] curves=[('GR', 'cv-ded85be6a7584161aa6077b0', 10, 150, 'model')]
      track tk-87ffa000f14c4861a1ffedc5 idx=2 w=150 agent_fields=[] curves=[('RHOB', 'cv-52c8d8b706934f4ba7c74592', 52, 61, 'model')]
      track tk-f359f503983449dea467b245 idx=3 w=150 agent_fields=[] curves=[('NPHI', 'cv-ae8f3de62fc24740a95a6077', 54, 63, 'model')]

**用户**：the user resized a track; clear your display overrides

6. 模型 → `paleo.well_view_get` {"view_ref":"wv-4f3d6dce48ad4e178b681a3e"}
   ⇐ ok=True code=None status=None contract=paleo.well-display.v1
      view: state=ready tracks=4 depth.data=[1000,1199.5] visible=[1050,1150] overrides={"count": 3, "depth_view": true}
      track tk-ab3a933835534b2686bac97f idx=1 w=250 agent_fields=[] curves=[('GR', 'cv-ded85be6a7584161aa6077b0', 10, 150, 'model')]
      track tk-87ffa000f14c4861a1ffedc5 idx=2 w=150 agent_fields=[] curves=[('RHOB', 'cv-52c8d8b706934f4ba7c74592', 52, 61, 'model')]
      track tk-f359f503983449dea467b245 idx=3 w=150 agent_fields=[] curves=[('NPHI', 'cv-ae8f3de62fc24740a95a6077', 54, 63, 'model')]

7. 模型 → `paleo.well_view_clear_overrides` {"state_token":"b359a4880297a1bc6b946bace568d145","view_ref":"wv-4f3d6dce48ad4e178b681a3e"}
   ⇐ ok=True code=None status=cleared contract=paleo.well-display.v1
      taken_over=1

8. 模型 → `paleo.well_view_get` {"view_ref":"wv-4f3d6dce48ad4e178b681a3e"}
   ⇐ ok=True code=None status=None contract=paleo.well-display.v1
      view: state=ready tracks=4 depth.data=[1000,1199.5] visible=[1000,1090.6197810943588] overrides={"count": 0, "depth_view": false}
      track tk-ab3a933835534b2686bac97f idx=1 w=250 agent_fields=[] curves=[('GR', 'cv-ded85be6a7584161aa6077b0', 50, 59, 'model')]
      track tk-87ffa000f14c4861a1ffedc5 idx=2 w=150 agent_fields=[] curves=[('RHOB', 'cv-52c8d8b706934f4ba7c74592', 52, 61, 'model')]
      track tk-f359f503983449dea467b245 idx=3 w=150 agent_fields=[] curves=[('NPHI', 'cv-ae8f3de62fc24740a95a6077', 54, 63, 'model')]

**用户**：read that view again

9. 模型 → `paleo.well_view_get` {"view_ref":"wv-4f3d6dce48ad4e178b681a3e"}
   ⇐ ok=False code=stale_view_ref status=None contract=paleo.well-display.v1
      payload={"code":"stale_view_ref","contract":"paleo.well-display.v1","ok":false}

10. 模型 → `paleo.well_view_list` {}
   ⇐ ok=True code=None status=None contract=paleo.well-display.v1
      views=0
