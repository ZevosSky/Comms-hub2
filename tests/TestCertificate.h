/**
 * @file TestCertificate.h
 * @brief What a test shows as its own when it plays an https server on this PC. Nobody vouches for it, so its key need not be a secret.
 *
 * RSA, and in DER: Windows has to take the key as well, where Qt leaves https to the system. An EC key in PKCS #8, which OpenSSL takes, was never
 * seen to work there.
 */
#pragma once

#include <QByteArray>
#include <QSslCertificate>
#include <QSslKey>

namespace hub::test
{

inline constexpr char CertificateDer[] =
    "MIIDajCCAlKgAwIBAgIUBwljfc0muJzzhVHM/e46nme+CFYwDQYJKoZIhvcNAQELBQAwGDEWMBQGA1UEAwwNQ29tbXMgSHViIGxhYjAgFw0yNjEyMjgw"
    "NDQ2MzlaGA8yMTI2MTIwNDA0NDYzOVowGDEWMBQGA1UEAwwNQ29tbXMgSHViIGxhYjCCASIwDQYJKoZIhvcNAQEBBQADggEPADCCAQoCggEBAJuBvJzM"
    "EXGXBwKuYYKAXdZ6w1prMm/Nia4ZJrN9UeAQ1SQ79o97psMDgA3nCWBtaVTcGAJ9dZmyXTw3/+kC2e8+esb58lUS8LJqeZevss9m1+ucpavaj0ixnIR2"
    "YVAF0hmMoJX/9zA7Xx4iG3u20YHXpf4HA2v5OOwI88e6LuB4Mq8VOs0IhgLRi+NVV61ttI0F/YOiCgLWM4iTcGdKRMgY7uonAKqrHGX1I0ZUh0ci+gwk"
    "c9YaO4f4IMheYuLTg9ZDxXOz9EcaRll6hHDdYfmgPHDdpL/yjHjyx6llttwEDRC93kCkFDprDq+Dd47/h209ekI/esu9HpUML0Z9+FcCAwEAAaOBqTCB"
    "pjAdBgNVHQ4EFgQUKOETNxR3NOyBKLz4xVUACfYQtdUwHwYDVR0jBBgwFoAUKOETNxR3NOyBKLz4xVUACfYQtdUwDwYDVR0TAQH/BAUwAwEB/zBTBgNV"
    "HREETDBKgghsYWIudGVzdIIKKi5sYWIudGVzdIIMYXBwLmxhYi50ZXN0ghBzdWIuYXBwLmxhYi50ZXN0ghJ3d3cuZWxzZXdoZXJlLnRlc3QwDQYJKoZI"
    "hvcNAQELBQADggEBAHSO8/DqAUyAew/g2YN1qxijzd2fH/sIW3H6CJxRzgDdPn0z+0dksYo85WxHfT0Zfq/UPEdK2uXr4yrGw4d8JGEX8zehF2Ni+4TF"
    "z7RekfBW/rdrZ5yaLbQ+lF/2nkPk8gbkoh+/HLvApk7shj7oNveQJYsQFCNtyautviQKYfsfoLt0qb+CpQamQQK3iGXcBVg1QuswhyrYw8F7nd+yq5m9"
    "wdk4wmrV4tmqMy4+YMdcIGGM/bT5tcm1QAhNiGdA4NkPjRlsmKdDhWFjwg21WVlH+v6ENA3yq5Bgk6+u0YCCb3w08N2yldJAYp45AvxAnG7tT1e/kxQm"
    "0LQdDwNcnTE=";
inline constexpr char KeyDer[] =
    "MIIEpAIBAAKCAQEAm4G8nMwRcZcHAq5hgoBd1nrDWmsyb82Jrhkms31R4BDVJDv2j3umwwOADecJYG1pVNwYAn11mbJdPDf/6QLZ7z56xvnyVRLwsmp5"
    "l6+yz2bX65ylq9qPSLGchHZhUAXSGYyglf/3MDtfHiIbe7bRgdel/gcDa/k47Ajzx7ou4HgyrxU6zQiGAtGL41VXrW20jQX9g6IKAtYziJNwZ0pEyBju"
    "6icAqqscZfUjRlSHRyL6DCRz1ho7h/ggyF5i4tOD1kPFc7P0RxpGWXqEcN1h+aA8cN2kv/KMePLHqWW23AQNEL3eQKQUOmsOr4N3jv+HbT16Qj96y70e"
    "lQwvRn34VwIDAQABAoIBACGpIZSnL5dw45mW+ZBwDN/iTusBjTdaPFUtKI1tsQ1ZV2myeRpx35US6uMXgZYX2Nb/lUrksVIFo9znGkPr1BTPZ3Aupl/3"
    "65YTKiLFa2Utk8tyawIaGy3XFFQv87yIpgPVxuTxNSaBk4NISr6qwgrjDRFBn2H93m5pOaugB4ma5JBUIhlbjpanYS5O2rw+jV5avT+yxU/raujlFmuv"
    "Q/O8pyEbQ1k2Y1dewd3770nnKolfhZAkciKUYoBSXdfEkcX4+LcDgXDyFVcG2fqI540n683IrtGIeTAg6nTndxto/jce4CyLy7tp4Z1ep1XFvSXdae/9"
    "Ca33GkjftcyvNTECgYEA0euu0OX0Ew9ueqDbA235W1tMfGumsJMDP41wj0BUJXhZxBFJwV5uNvUOuQ8pyYZhGUg/cLln6vrtcdhSg6tvHQ6emadM8d3v"
    "evSb5f6jsH81oZvEQ8kXpawwp2C/hp0WDpWjRvmBIVcNstzf+w0SyASo+/P81wzfYYfQvapBOJ0CgYEAvaRP9PAb68hdsVU+uPXpeUN62xlaXHTBZbyy"
    "gGlyylVCBWNXhLrmhK7U/wuSTVRddltDVuxxBPS5dP9VbJ9B3qrd0rAQ9UPkjfIOyJOYLiy4VFmn7lUalz4MiX63XjYMm1WVrVcpcLgGd4TR0M+Ax7eA"
    "wTHf3K42s1foDy42AIMCgYEAiHrz6KtpGa9Rw/arDjrFAYmFW+tdr7WVSg96XBiV3Nq3egtHaaosfBytmtHp+DUfEiHv5SkWECdek0LyutqN3lVv9jRY"
    "iXQizE0WwtzgrdK3GsA8RVoLvtIJu/jh7PJasdbGFlIHi5aeuGh0UzP3vwWQnGbQPz0GStHTfEyiJN0CgYEAlkGYMIQGO1z4D0dxeO8u26vBrdN6qwK/"
    "MTK/Y8so7nN66fX6I+pKNxqnHKU4eBi+LMbGphqUuc6FGtQsBPJyKFDNjN9/sDTo5CbD29xFmWBJdFvNGKNJfEfnexFxjC3a80BuZXdIGE1WomAUNhQS"
    "/yq/01MHAjzujk66STzeAK0CgYAUGoSoq9WzIqmcp0HBjJXS5ijcj3BSaBlASy7jA0F914HJdxE7dQBJTg2eXijzTd9m70yluBjberu9E6eb4yWtdpzA"
    "OryCZmhvvmoGgPCPbYux5qPvcEWVtISMPy3LB6nNn4RkgUtV5suHaP/BI6lNcD7lAQ49CxsCP7K8sqBZ5g==";

inline QSslCertificate certificate() { return QSslCertificate(QByteArray::fromBase64(CertificateDer), QSsl::Der); }
inline QSslKey certificateKey() { return QSslKey(QByteArray::fromBase64(KeyDer), QSsl::Rsa, QSsl::Der); }

} // namespace hub::test
