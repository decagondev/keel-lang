# keel-lsp(1): requests before initialize; unknown methods; bad messages; shutdown, then exit.
raw {"jsonrpc":"2.0","id":1,"method":"textDocument/hover","params":{}}
init
raw {"jsonrpc":"2.0","id":2,"method":"no/such","params":{}}
raw {"jsonrpc":"2.0","id":3,"method":"textDocument/hover","params":{"textDocument":{"uri":"file:///nowhere.kl"},"position":{"line":0,"character":0}}}
raw {"jsonrpc":"2.0","id":4,"method":"textDocument/codeLens","params":{"textDocument":{"uri":"https://example.org/x.kl"}}}
garbage {not json
garbage [1,2]
raw {"jsonrpc":"2.0","method":"no/such/notification","params":{}}
raw {"jsonrpc":"2.0","id":5,"method":"shutdown"}
raw {"jsonrpc":"2.0","id":6,"method":"textDocument/codeLens","params":{}}
exit
