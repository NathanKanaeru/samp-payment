# Provider: NOWPayments

NOWPayments lets players pay in **crypto** (BTC, ETH, USDT and 100+
other tickers) against a fiat-priced invoice: you price in USD/EUR/etc.
(minor units), the player sends crypto to a deposit address, and the
plugin confirms via IPN webhook or polling. Generic
[Payment API](Payment-API.md) only (`PAY_PROVIDER_NOWPAYMENTS` +
`PAY_METHOD_CRYPTO`).

## Dashboard setup

1. Create a NOWPayments account and complete the store setup
   (payout wallet / outcome address for the coins you accept).
2. Copy the **API key** into `nowpayments_api_key`.
3. Copy the **IPN secret** into `nowpayments_ipn_secret` — it verifies
   IPN callbacks.
4. The IPN callback URL is your public webhook endpoint, default path
   `/payment/nowpayments` (`webhook_path_nowpayments`), e.g.
   `https://pay.example.com/payment/nowpayments`. See
   [Webhooks](Webhooks.md).

Config keys: [Configuration](Configuration.md#nowpayments).

## Merchant activation

- There is no separate sandbox/live key pair in this integration: the
  API key decides the account. Test with small real amounts first.
- The coins you can accept depend on your NOWPayments account/store
  configuration (payout wallets set up per coin). A ticker that is not
  enabled on the account fails at create time with a gateway error.
- Minimum payment amounts per coin are set by NOWPayments/network fees;
  very small fiat prices may be rejected for expensive-to-send coins.

## Method and channel

| Method | Channel | Instruction |
|---|---|---|
| `PAY_METHOD_CRYPTO` | Ticker, e.g. `btc`, `eth`, `usdttrc20`, `ltc`, `doge` | Crypto address (value = address, label = ticker) |

```pawn
// Price USD 5.00 = 500 minor units, pay in BTC
new invoiceid = PAY_CreatePayment(playerid, 500, "USD",
    PAY_PROVIDER_NOWPAYMENTS, PAY_METHOD_CRYPTO, "btc",
    reference, "Donasi VIP", 3600, playerName);
```

Flow details:

- `OnPaymentCreated()` returns `PAY_INSTR_CRYPTO_ADDRESS` with the
  deposit address; show the player the address, the coin, and the exact
  crypto amount NOWPayments quotes (the fiat price is converted at
  creation).
- Confirmation can take minutes (block confirmations). Give crypto
  invoices a generous `expiry_seconds` (e.g. 3600).
- Cancel is local: an unpaid payment simply lapses.
- **Refunds are manual** through the NOWPayments dashboard — crypto
  payments cannot be pulled back by the plugin. `PAY_RefundPayment()`
  is not a substitute; handle refund requests by sending a new
  transaction yourself if you choose to.

## Webhook (IPN)

- Path: `webhook_path_nowpayments`, default `/payment/nowpayments`.
- Verification: `x-nowpayments-sig` header must equal HMAC-SHA512 of
  the JSON body **re-serialised with keys sorted alphabetically
  (recursively)**, keyed with `nowpayments_ipn_secret`. Note the raw
  body is *not* signed as-is — the plugin sorts first, per NOWPayments
  IPN docs.
- Polling the payment status is the fallback when IPN cannot reach you.
- Details and reverse proxy: [Webhooks](Webhooks.md).

## Proof status (honest)

- **Mock/host-proven only.** Create/status/IPN-verification flows pass
  against fixtures and the mock gateway (part of the 134/134 host
  tests), including the sorted-JSON HMAC-SHA512 signature.
- **Not yet live-tested** — waiting on an API key. Treat the first real
  payments as a test: small amounts, watch the dashboard, and confirm
  `OnPaymentPaid()` fires before advertising crypto donations.

Full ledger: [../docs/API-COVERAGE.md](../docs/API-COVERAGE.md).
