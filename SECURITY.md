# Security Policy

English · [简体中文](#安全政策)

## Supported versions

MapWeaver is pre-release (`0.1.x`). Only the `main` branch is supported. There are no maintained release branches and no backports.

## How to report a vulnerability

**Do not open a public issue.** Use this repository's **Security** tab → **Report a vulnerability** (GitHub private vulnerability reporting). If that is unavailable, contact the repository owner through GitHub and state only that you need a private channel.

Please include:

- The affected component and version or commit.
- The exact conditions needed to trigger the problem, including the service type (WMS / WMTS / XYZ / ArcGIS REST) and the CRS or image format involved, if relevant.
- What you expected versus what happened.
- A minimal reproduction, if you can produce one. Synthetic or fixture data is preferred — do not send real credentials, private tokens, or production map data.
- Your assessment of impact, and whether you plan to publish.

Redact secrets from logs and screenshots before sending them.

## What counts as a security issue here

MapWeaver handles network access, connection-scoped credentials, OAuth, token issuance and untrusted parser input. Reports in these areas are especially valuable:

- **Credential leakage** — secrets appearing in logs, diagnostics, error text, frame metadata, connection files, or in an unexpected request target.
- **Identity confusion** — credentials for one connection being applied to another target, a revoked identity still producing results, or a dynamic export image reference inheriting a parent token.
- **Authorization bypass** — a resource being accessed through a path that the configured scope does not actually cover, or an unauthorized redirect target receiving a request.
- **Signature-reference over-granting** — a signed image reference being accepted from an origin or path root that was not explicitly granted.
- **OAuth and PKCE defects** — a mismatched `state`, wrong issuer, wrong host, replayed exchange code, or a callback that yields an identity after cancellation, release, timeout or close.
- **Parser and memory safety** — crashes, out-of-bounds access or unbounded allocation reachable through capability XML, image files, tile responses or ArcGIS JSON.
- **Budget and availability** — a remote service being able to exhaust memory, threads or time in a way that the documented resource accounting should have prevented.
- **TLS handling** — a certificate error, hostname mismatch or expiry being silently accepted.

## Design boundaries that are not vulnerabilities

Several behaviours are deliberate product decisions, documented in the repository. Reporting them as vulnerabilities will not produce a fix:

- **HTTP/HTTPS mixed operation addresses are accepted by default.** Anonymously declared operation endpoints and ordinary redirects may switch scheme. The project treats compatibility with real, imperfect map services as a priority over additional hardening. The credential-carrying path is separate and requires explicit opt-in per scope.
- **Query-string API keys travel in the request target.** This is inherent to that authentication scheme and is documented, as is the fact that a TLS-terminating proxy or the server may log it.
- **Secrets are session-only by default.** On Windows, protected storage is an explicit opt-in and is bound to the current user and connection. Core does not read or write persistent secret storage.
- **Signed image references are consumed as opaque credentials.** They are not validated, only constrained by origin.
- **No RSS or process-wide memory cap is claimed.** Budgets are measured on real allocations attributed to the runtime; operating-system and third-party internals are outside that ledger.
- **The desktop accepts plain HTTP service entry points** without an extra confirmation dialog, and WMS version, format and determinable CRS declarations are adapted automatically rather than pushed onto the user.

If you believe one of these boundaries is being violated in a way the documentation does not describe — for example, a credential sent over HTTP when the scope did not allow it — that **is** a valid report.

## Out of scope

- Vulnerabilities in third-party libraries. Please report those upstream; tell us if MapWeaver's pinned configuration makes the impact materially worse.
- Denial of service against a remote map service.
- Issues that require an attacker to control the local machine, the user's own configuration files, or the build environment.
- Absence of features (for example, a map service category that is not implemented yet). Those belong in Issues.
- Results obtained by weakening the project's own validation, passing test fixtures into a product build, or using build artifacts that were not produced from a reviewed commit.

## Response expectations

This is an owner-directed project with no dedicated security team and no guaranteed response SLA. Reports are read and triaged as quickly as the maintainer can, with priority given to credential exposure and authorization bypass. You will receive an acknowledgement when the report is triaged. If a fix is warranted, it will land on `main` with the same evidence standard as any other change, and you will be credited unless you ask otherwise.

---

# 安全政策

[English](#security-policy) · 简体中文

## 支持的版本

MapWeaver 目前是预发布版本（`0.1.x`）。只维护 `main` 分支，没有发布分支，也不提供回移植。

## 如何报告漏洞

**请不要开公开 Issue。** 请使用本仓库的 **Security** 标签页 → **Report a vulnerability**（GitHub 私密漏洞报告）。如果该入口不可用，请通过 GitHub 联系仓库所有者，并且只说明你需要一个私下沟通的渠道。

报告请包含：

- 受影响的组件，以及版本或提交号。
- 触发问题所需的准确条件，涉及服务类型（WMS / WMTS / XYZ / ArcGIS REST）、坐标系或图像格式时请一并说明。
- 你预期的结果与实际发生的结果。
- 如果能够构造，请给出最小复现。优先使用合成数据或夹具数据——不要发送真实凭据、私有令牌或生产地图数据。
- 你对影响范围的判断，以及是否打算公开。

发送之前请先从日志和截图中抹去秘密。

## 在这个项目里，什么算安全问题

MapWeaver 处理网络访问、按连接绑定的凭据、OAuth、令牌签发以及不受信任的解析输入。以下几类报告尤其有价值：

- **凭据泄漏**——秘密出现在日志、诊断信息、错误文本、帧元数据、连接文件中，或出现在非预期的请求目标里。
- **身份混淆**——某条连接的凭据被用到另一个目标；已撤销的身份仍能产出结果；动态导出后的图像引用继承了父令牌。
- **授权绕过**——资源通过配置范围实际并不覆盖的路径被访问；未获授权的重定向目标收到请求。
- **签名引用超授权**——接受了一个并未被显式授权的原点或路径根下的签名图像引用。
- **OAuth 与 PKCE 缺陷**——`state` 不匹配、发行方或主机错误、换码被重放，或者在取消、释放、超时、关闭之后仍然通过回调产生可用身份。
- **解析与内存安全**——通过能力 XML、图像文件、瓦片响应或 ArcGIS JSON 可达的崩溃、越界访问或无界分配。
- **预算与可用性**——远端服务能够以文档化的资源记账本应阻止的方式耗尽内存、线程或时间。
- **TLS 处理**——证书错误、主机名不匹配或证书过期被静默接受。

## 属于设计边界、不是漏洞的行为

以下行为是有据可查的产品决定。把它们当作漏洞报告不会带来修复：

- **默认接受 HTTP/HTTPS 混合的操作地址。** 匿名声明的操作端点和普通跳转允许切换协议。项目把兼容真实但不规范的地图服务置于额外加固之上。携带凭据的路径是另一条通道，需要按范围显式开启。
- **查询参数形式的 API 密钥会出现在请求目标中。** 这是该认证方式本身的性质，文档中已明确说明：TLS 终止代理或服务器可能记录它。
- **秘密默认只在本次会话内有效。** Windows 上的受保护保存需要显式勾选，并与当前用户和当前连接绑定。核心不读写持久化的秘密存储。
- **签名图像引用按不透明凭据消费。** 不校验其内容，只按原点约束。
- **不承诺进程 RSS 或全局内存上限。** 预算按归属到运行时的真实分配计量；操作系统与第三方内部不在该账本之内。
- **桌面直接接受明文 HTTP 服务入口**，不额外弹确认框；WMS 版本、格式和可确定的 CRS 声明由程序适配，不转嫁给用户。

如果你认为上述某条边界被以文档未描述的方式突破了——例如凭据在范围未允许的情况下被发送到一个 HTTP 目标——那**确实**是有效报告。

## 不在受理范围

- 第三方库自身的安全问题。请向对应上游报告；如果本项目的固定配置显著放大了影响，请告知我们。
- 针对远端地图服务的拒绝服务。
- 需要攻击者控制本机、用户自己的配置文件或构建环境的问题。
- 功能缺失（例如某个尚未实现的地图服务类别）。这类请走 Issue。
- 通过放宽本项目自身的校验、把测试夹具带进产品构建、或使用并非由已审阅提交产生的构建产物得到的结果。

## 响应预期

这是一个所有者主导的项目，没有专职安全团队，也不承诺响应时限。维护者会在力所能及的范围内尽快阅读和分级，凭据泄漏与授权绕过优先处理。分级后会回复确认。如果确实需要修复，它会以与其他改动相同的证据标准进入 `main`；除非你要求匿名，我们会注明你的贡献。
