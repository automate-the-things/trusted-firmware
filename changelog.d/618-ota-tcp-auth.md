- ethernet-transport, ota: the Ethernet allow-list admits `OTA_ACTIVATE`
  (`0x6D`), `OTA_CONFIRM` (`0x6E`) and `OTA_AUTH` (`0x6F`) over TCP (owner
  ruling 1881 TF-1); they answered `TFW_ERR_UNKNOWN_CMD` there before.
  `AUTH_CHALLENGE`, `AUTH_RESPONSE` and `OTA_INFO` stay serial only.
- ota: an authorization is its connection's. The transport drops a held
  `OTA_AUTH` and the auth session when a frame comes on another connection than
  the last: a TCP redial, or serial after TCP and the reverse. An admitted TCP
  frame, such as an `OTA_STATUS` poll, therefore ends an operator's session on
  serial. No command id and no status code change.
