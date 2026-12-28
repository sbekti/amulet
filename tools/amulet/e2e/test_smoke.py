"""Is the charm fit to be tested at all?"""
from charm import until

# link.register needs one 16 KiB DMA-capable block, or the tunnel never comes up.
DMA_LARGEST_FLOOR = 16 * 1024
# The lowest internal free since boot: 17 KiB measured after the PSRAM move; 0 starved the link before it.
INT_MIN_FLOOR = 8 * 1024


def test_the_charm_is_up(board):
    until(board.online, 60, "the charm online")   # it may just have started
    assert board.page() == "face" and board.app()["state"] == "idle"
    int_min = int(board.ask(">tasks", r"@heap internal \d+ (\d+) ").group(1))
    dma_largest = int(board.expect(r"@heap dma \d+ \d+ (\d+)", 5).group(1))
    assert dma_largest >= DMA_LARGEST_FLOOR and int_min >= INT_MIN_FLOOR, (dma_largest, int_min)
