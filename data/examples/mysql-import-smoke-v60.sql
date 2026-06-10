-- v60 MySQL import fixture
CREATE DATABASE IF NOT EXISTS `app`;
USE `app`;
CREATE TABLE `users` (id BIGINT PRIMARY KEY AUTO_INCREMENT, name VARCHAR(80), profile JSON);
INSERT IGNORE INTO `users` VALUES (1, 'Mario', '{""tier"": ""admin""}');
SELECT * FROM `users` LIMIT 5,10;
