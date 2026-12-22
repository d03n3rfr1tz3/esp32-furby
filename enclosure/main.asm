partdown 2
assembly "Furby base" {
  use base = part("base.part")
  use gauge = part("gauge.part")
  // The gauge only lies beside the base; it isn't part of the Furby.
  frame beside = place(origin: [base.base_w + 20, 0, 0], z: [0, 0, 1], x: [1, 0, 0])
  joint base_place = fixed(world, base.seat, same_way: true)
  joint gauge_place = fixed(beside, gauge.seat, same_way: true)
}
