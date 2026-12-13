# coffee_flow

Pure C brewing state machine for Timemore Black Mirror 2 dual-sensor brewing,
with no BLE, UI, RTOS, or timer dependencies.

- Selecting a brewer arms dual-scale pour detection immediately (`CW_READY`),
  with no empty-server capture and no GATT commands sent to the scale.
- Dry coffee dose is watch-owned (`cw_set_dose` / `cw_adjust_dose` in 0.5 g
  steps while Ready), frozen at pour start, and persisted by the host when
  pouring begins.
- Pour start, role assignment (total vs cup), drip flow, slow-drip advisory
  hints, dripper-lift end, late drips, and resume all run through `duo.h`.
- `cw_scale_weights` accepts dual-channel notifications only from the active
  scale connection epoch; `cw_rs_message` accepts only fresh DiFluid RS
  measurements after entering `CW_TDS`.
