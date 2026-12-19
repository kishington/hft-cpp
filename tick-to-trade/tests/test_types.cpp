#include "test_check.hpp"
#include "hft/tick2trade/types.hpp"

int main() {
  using hft::t2t::SystemConfig;
  using hft::t2t::MarketDataMessage;

  SystemConfig config;
  CHECK(config.max_order_quantity == 1000);
  CHECK(config.max_position == 100000);
  CHECK(config.seed == 1);
  CHECK(config.instruments.empty());

  MarketDataMessage message;
  CHECK(message.sequence == 0);
  CHECK(message.kind == hft::t2t::MessageKind::Quote);

  CHECK(tick2trade_test_failures == 0);
  return tick2trade_test_failures == 0 ? 0 : 1;
}
