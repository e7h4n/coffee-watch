# Acceptance checklist

- [ ] Timemore Black Mirror 2 connects by advertised name without RS; all four
      brewers can be selected by swipe/Next.
- [ ] Bottom press/release and Select agree; dragging out cancels.
- [ ] Confirming a brewer enters Ready directly without empty-server capture or
      GATT writes to the scale.
- [ ] Ready displays the persisted watch dose (default 15.0 g); `-0.5g` / `+0.5g`
      touch buttons, short Next/Select, and swipe adjust the dose in 0.5 g steps
      within 1.0–100.0 g.
- [ ] Pouring starts brewing automatically (bed-probe heat + weight rise, or
      weight-only without a recent probe reading) and persists the dose to NVS
      so the next reboot restores it.
- [ ] Total vs. cup channels are identified automatically regardless of wire
      channel order; a warm hand, stirring, or valve opening never starts or
      stops a brew; Back discards a rinse false start and re-arms Ready.
- [ ] Lifting the dripper ends the brew at the observed drop timestamp and
      advances directly to Waiting TDS with the cup channel's beverage mass.
- [ ] Lifting the server (both channels falling together) never ends the brew;
      after dripper lift, late drips raise beverage until server lift freezes it
      and pouring ≥3 g resumes the brew.
- [ ] Slow-drip advisory chirp triggers on quiet 0.1–0.2 g cup steps ≥1 s apart
      and never ends the brew.
- [ ] Weight/ml and calculation inputs have one decimal, correctly rounded.
- [ ] Only a fresh normal RS result after Waiting TDS produces the report.
- [ ] Numerical report and chart use identical calculated values; Switch and
      AeroPress use immersion extraction, V60 and Hoop use beverage extraction.
- [ ] Result pages advance every 5 seconds; swipe/Next turns and restarts the
      interval; the curve page matches the uploaded dual-channel trace CSV
      (`t_ms,weight_g,probe_c,out_g`) and the record has `scales: 2`.
- [ ] After a reboot or Home the carousel starts at the last confirmed brewer
      and Ready starts at the last poured dose.
- [ ] Back/long Home work; key chords consume short presses.
- [ ] Losing the scale before the pour returns Home; mid-brew interrupts; after
      entering Waiting TDS, scale power-off does not interrupt RS or the report.
- [ ] Reconnect never resumes an interrupted brew automatically.
- [ ] Serial `probe` reads about 3.0 V on G8 at room temperature; 90 °C water
      reads 88–92 °C.
- [ ] Boot shows Home; Black Mirror 2 connecting opens the brewer carousel,
      attaching the RoastWatch color sensor opens roast color, whichever is first.
- [ ] Color mode warm-up, 3-reading group, Dropbox upload, and baking-soda
      calibration continue to pass.

Automated checks run with `python3 -m unittest discover -s tools -v`.
Physical checks are a checklist, not an assertion that every release passed them.
